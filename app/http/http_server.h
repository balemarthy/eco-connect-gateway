/*
 * Minimal HTTP/1.1 server on the lwIP netconn API, port 80.
 * One connection at a time, "Connection: close" after every response.
 * Routes and their JSON are in http_router.h.
 */
#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#define HTTP_PORT                80U
/* The whole request (all its bytes) must arrive within this time, or the answer is 408.
   Well inside the task's 8 s supervisor window (http_server.c). */
#define HTTP_REQUEST_DEADLINE_MS 5000U

void http_server_start(void);

#endif /* HTTP_SERVER_H */
