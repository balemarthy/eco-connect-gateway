/*
 * Host tests: readings database (app/db/reading_db.c) on the real SQLite 3.55.0
 * amalgamation, built with the firmware's options (app/db/sqlite_cfg.h) and VFS
 * (app/db/sqlite_os.c).
 *
 * Also prints, on this host, the SQLite heap peak for the firmware workload and the
 * smallest heap it runs in. A 64-bit host has bigger pointers and structures than the
 * Cortex-M4, so these are an upper bound. Cortex-M4 heap and stack figures come from
 * tools/qemu_m4/ (same workload, emulated Cortex-M4); the board reports its own through
 * the registry key "db" (heap_peak, stack_free_words).
 */
#include <stdio.h>
#include <string.h>

#include "reading_db.h"
#include "test_util.h"

#define WORKLOAD_ROWS 1000U

static _Alignas(8) unsigned char heap[READING_DB_HEAP_BYTES];

static reading_t make(uint32_t i)
{
    reading_t r;
    memset(&r, 0, sizeof r);
    r.seq = i;
    r.node = 1U;
    r.status = READING_OK;
    r.value_centi = (int32_t)i;
    r.timestamp_ms = i * 2000U;
    return r;
}

/* the firmware's pattern: one insert per reading, a summary now and then */
static bool workload(void *buf, uint32_t size, uint32_t rows)
{
    reading_db_summary_t s;
    if (!reading_db_open(buf, size)) {
        return false;
    }
    bool ok = true;
    for (uint32_t i = 0U; i < rows && ok; i++) {
        reading_t r = make(i);
        ok = reading_db_insert(&r);
        if (ok && (i % 50U) == 0U) {
            ok = reading_db_summary(&s);
        }
    }
    ok = ok && reading_db_summary(&s);
    reading_db_close();
    return ok;
}

static void empty_and_small(void)
{
    reading_db_summary_t s;
    CHECK(reading_db_open(heap, sizeof heap));
    CHECK(!reading_db_open(heap, sizeof heap));         /* already open */
    CHECK(reading_db_summary(&s));
    CHECK_EQ_INT(s.rows, 0);
    CHECK_EQ_INT(s.min_centi, 0);

    for (uint32_t i = 0U; i < 10U; i++) {
        reading_t r = make(i);
        r.value_centi = (int32_t)(100U + i);              /* 100..109 */
        if (i == 3U) {
            r.status = READING_SENSOR_ERROR;
        }
        CHECK(reading_db_insert(&r));
    }
    CHECK(reading_db_summary(&s));
    CHECK_EQ_INT(s.rows, 10);
    CHECK_EQ_INT(s.errors, 1);
    CHECK_EQ_INT(s.min_centi, 100);
    CHECK_EQ_INT(s.max_centi, 109);
    CHECK_EQ_INT(s.avg_centi, 105);                      /* round(104.5) */
    CHECK_EQ_INT(s.first_seq, 0);
    CHECK_EQ_INT(s.last_seq, 9);
    reading_db_close();
}

static void negative_values(void)
{
    reading_db_summary_t s;
    CHECK(reading_db_open(heap, sizeof heap));
    const int32_t v[] = { -510, -490, 2510 };
    for (uint32_t i = 0U; i < 3U; i++) {
        reading_t r = make(i);
        r.value_centi = v[i];
        CHECK(reading_db_insert(&r));
    }
    CHECK(reading_db_summary(&s));
    CHECK_EQ_INT(s.min_centi, -510);
    CHECK_EQ_INT(s.max_centi, 2510);
    CHECK_EQ_INT(s.avg_centi, 503);                      /* 1510 / 3 = 503.33 */
    reading_db_close();
}

static void keeps_last_rows(void)
{
    reading_db_summary_t s;
    CHECK(reading_db_open(heap, sizeof heap));
    for (uint32_t i = 0U; i < WORKLOAD_ROWS; i++) {
        reading_t r = make(i);
        CHECK(reading_db_insert(&r));
    }
    CHECK(reading_db_summary(&s));
    CHECK_EQ_INT(s.rows, READING_DB_MAX_ROWS);
    CHECK_EQ_INT(s.first_seq, WORKLOAD_ROWS - READING_DB_MAX_ROWS);
    CHECK_EQ_INT(s.last_seq, WORKLOAD_ROWS - 1U);
    CHECK_EQ_INT(s.min_centi, (int32_t)(WORKLOAD_ROWS - READING_DB_MAX_ROWS));
    CHECK_EQ_INT(s.max_centi, (int32_t)(WORKLOAD_ROWS - 1U));
    CHECK_EQ_INT(s.avg_centi, 872);                      /* round((744 + 999) / 2) */

    reading_db_stats_t st;
    reading_db_stats(&st);
    CHECK_EQ_INT(st.heap_size, READING_DB_HEAP_BYTES);
    CHECK(st.heap_peak > 0U && st.heap_peak <= st.heap_size);
    CHECK(st.heap_used <= st.heap_peak);
    printf("  host heap: peak %u of %u bytes after %u inserts (memsys5 blocks)\n",
           (unsigned)st.heap_peak, (unsigned)st.heap_size, (unsigned)WORKLOAD_ROWS);
    reading_db_close();
}

static void bad_input(void)
{
    reading_db_summary_t s;
    reading_t r = make(1U);
    CHECK(!reading_db_insert(&r));                       /* not open */
    CHECK(!reading_db_summary(&s));
    CHECK(!reading_db_open(NULL, 1024U));
    CHECK(!reading_db_open(heap, 0U));
    CHECK(!reading_db_open(heap, 512U));                 /* far too small: fails cleanly */
    CHECK(reading_db_open(heap, sizeof heap));           /* and SQLite starts again after it */
    CHECK(reading_db_insert(&r));
    CHECK(!reading_db_insert(NULL));
    CHECK(!reading_db_summary(NULL));
    reading_db_close();
}

/* smallest heap, in 1 KB steps, in which the whole workload succeeds */
static void smallest_heap(void)
{
    uint32_t found = 0U;
    for (uint32_t kb = 4U; kb <= READING_DB_HEAP_BYTES / 1024U; kb++) {
        if (workload(heap, kb * 1024U, WORKLOAD_ROWS)) {
            found = kb;
            break;
        }
    }
    CHECK(found != 0U);
    printf("  host heap: smallest that runs the workload: %u KB (firmware gives %u KB)\n",
           (unsigned)found, (unsigned)(READING_DB_HEAP_BYTES / 1024U));
}

int main(void)
{
    RUN(empty_and_small);
    RUN(negative_values);
    RUN(keeps_last_rows);
    RUN(bad_input);
    RUN(smallest_heap);
    TEST_SUMMARY("test_db");
}
