/*
 * HTTP server task: accept, read one request (bounded), route, answer, close.
 *
 * All buffers are static and sized by HTTP_REQUEST_MAX / HTTP_RESPONSE_BODY_MAX.
 * lwIP itself takes the PCB, netconn and pbufs from its static pools; the
 * FreeRTOS port creates each connection's mailbox from heap_4 (returned when
 * the connection is deleted).
 */
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "lwip/api.h"

#define LOG_TAG LOG_MOD_HTTP
#include "log.h"

#include "http_response.h"
#include "http_router.h"
#include "http_server.h"
#include "net_init.h"
#include "supervisor.h"

#define HTTP_STACK_WORDS        1024U
#define HTTP_PRIORITY           (tskIDLE_PRIORITY + 2U)
#define HTTP_RESPONSE_BODY_MAX  1536U
#define HTTP_HEADER_MAX         256U
/* Fix B: with a send timeout set, a write waits for room in the send buffer at most this
   long, and netconn_close() gives up after this long instead of 20 s
   (LWIP_TCP_CLOSE_TIMEOUT_MS_DEFAULT). lwIP checks the time when an ACK arrives or at its
   TCP poll, every 1 s, so each can take up to this + 1 s. Must not be 0 (0 = no timeout). */
#define HTTP_SEND_TIMEOUT_MS     1000

static StaticTask_t task_tcb;
static StackType_t  task_stack[HTTP_STACK_WORDS];

static char req_buf[HTTP_REQUEST_MAX];
static char body_buf[HTTP_RESPONSE_BODY_MAX];
static char hdr_buf[HTTP_HEADER_MAX];
static sup_id_t sup_id = SUP_INVALID;

/* Reads until a full request is parsed, the buffer is full, or the peer stops. */
static http_parse_t read_request(struct netconn *c, http_request_t *req, bool *got_any)
{
    size_t len = 0U;
    http_parse_t pr = HTTP_PARSE_INCOMPLETE;

    const TickType_t start  = xTaskGetTickCount();
    const TickType_t budget = pdMS_TO_TICKS(HTTP_REQUEST_DEADLINE_MS);

    *got_any = false;
    while (pr == HTTP_PARSE_INCOMPLETE) {
        TickType_t used = xTaskGetTickCount() - start;
        if (used >= budget) {
            return HTTP_PARSE_INCOMPLETE;            /* too slow overall: 408 */
        }
        /* wait at most for what is left; never 0, which means "wait forever" in lwIP */
        netconn_set_recvtimeout(c, (int)((budget - used) * portTICK_PERIOD_MS));
        struct netbuf *nb = NULL;
        if (netconn_recv(c, &nb) != ERR_OK) {
            return HTTP_PARSE_INCOMPLETE;            /* timeout or closed */
        }
        *got_any = true;
        do {
            void *data;
            u16_t n;
            netbuf_data(nb, &data, &n);
            size_t room = sizeof req_buf - len;
            size_t take = (n < room) ? n : room;
            memcpy(&req_buf[len], data, take);
            len += take;
        } while (netbuf_next(nb) >= 0);
        netbuf_delete(nb);

        pr = http_parse_request(req_buf, len, req);
        if (pr == HTTP_PARSE_INCOMPLETE && len >= sizeof req_buf) {
            pr = HTTP_PARSE_TOO_LARGE;
        }
    }
    return pr;
}

/* Fix B: header and body in one call that reports how many bytes lwIP took.
   netconn_write() cannot be used once a send timeout is set: it then returns ERR_VAL
   without sending anything (lwIP api_lib.c, netconn_write_vectors_partly). The largest
   response (256 + 1536 B) fits the empty send buffer (2 x TCP_MSS = 2920 B), so normally
   this returns at once; it waits (at most HTTP_SEND_TIMEOUT_MS) only if lwIP is short
   of memory. */
static bool send_response(struct netconn *c, const char *hdr, size_t hlen, const char *body, size_t blen)
{
    struct netvector v[2] = { { hdr, hlen }, { body, blen } };
    size_t written = 0U;
    err_t e = netconn_write_vectors_partly(c, v, (blen > 0U) ? 2U : 1U, NETCONN_COPY, &written);
    return e == ERR_OK && written == hlen + blen;
}

static void serve(struct netconn *c)
{
    http_request_t  req;
    http_response_t resp = { .body = body_buf, .body_size = sizeof body_buf };
    bool got_any;

    netconn_set_sendtimeout(c, HTTP_SEND_TIMEOUT_MS);
    http_parse_t pr = read_request(c, &req, &got_any);
    sup_checkin(sup_id);                             /* Fix A: the read is over, the task is alive */

    switch (pr) {
    case HTTP_PARSE_OK:
        http_route(&req, &resp);
        break;
    case HTTP_PARSE_TOO_LARGE:
        http_error_response(413, "request too large", &resp);
        break;
    case HTTP_PARSE_BAD:
        http_error_response(400, "bad request", &resp);
        break;
    default:
        if (!got_any) {
            return;                                  /* connected and said nothing */
        }
        http_error_response(408, "request timeout", &resp);
        break;
    }

    size_t hlen = http_response_header(&resp, hdr_buf, sizeof hdr_buf);
    if (hlen > 0U && !send_response(c, hdr_buf, hlen, resp.body, resp.body_len)) {
        LOG_W("response not sent completely");
    }
    if (pr == HTTP_PARSE_OK) {
        if (resp.status == 200 && req.method == HTTP_GET) {
            gw_post(GW_EV_REPORT);                   /* a client got data */
        }
        LOG_I("%s %s %d", req.method_text, req.path, resp.status);
    } else {
        LOG_W("rejected request: %d", resp.status);
    }
}

static void http_task(void *arg)
{
    (void)arg;
    while (!net_stack_ready()) {
        sup_checkin(sup_id);
        vTaskDelay(pdMS_TO_TICKS(100U));
    }

    struct netconn *listener = netconn_new(NETCONN_TCP);
    if (listener == NULL || netconn_bind(listener, IP_ADDR_ANY, HTTP_PORT) != ERR_OK ||
        netconn_listen(listener) != ERR_OK) {
        LOG_E("cannot listen on :%u", (unsigned)HTTP_PORT);
        for (;;) {                                   /* keep checking in: the rest still works */
            sup_checkin(sup_id);
            vTaskDelay(pdMS_TO_TICKS(1000U));
        }
    }
    netconn_set_recvtimeout(listener, 1000);         /* accept() returns every second */
    LOG_I("listening :%u", (unsigned)HTTP_PORT);

    for (;;) {
        struct netconn *c = NULL;
        err_t e = netconn_accept(listener, &c);
        sup_checkin(sup_id);
        if (e == ERR_OK) {
            serve(c);
            (void)netconn_close(c);
            (void)netconn_delete(c);
        }
    }
}

void http_server_start(void)
{
    sup_id = sup_register("http", 8000U);
    TaskHandle_t h = xTaskCreateStatic(http_task, "http", HTTP_STACK_WORDS, NULL, HTTP_PRIORITY,
                                       task_stack, &task_tcb);
    configASSERT(h != NULL);
}
