/*
 * Readings database (make SQLITE=1): see reading_db.h.
 * Three prepared statements, made once at open: insert, prune, summary.
 */
#include <stddef.h>

#include "sqlite_cfg.h"
#include "sqlite3.h"

#include "reading_db.h"

static const char SQL_SCHEMA[] =
    "CREATE TABLE readings(id INTEGER PRIMARY KEY, seq INTEGER, node INTEGER,"
    " status INTEGER, value INTEGER, t_ms INTEGER)";
static const char SQL_INSERT[] =
    "INSERT INTO readings(seq, node, status, value, t_ms) VALUES(?1, ?2, ?3, ?4, ?5)";
static const char SQL_PRUNE[] = "DELETE FROM readings WHERE id <= ?1";
static const char SQL_SUMMARY[] =
    "SELECT count(*), sum(status <> 0), min(value), max(value),"
    " CAST(round(avg(value)) AS INTEGER), min(seq), max(seq) FROM readings";

static sqlite3      *db;
static sqlite3_stmt *st_insert;
static sqlite3_stmt *st_prune;
static sqlite3_stmt *st_summary;
static uint32_t      heap_size;
static bool          started;           /* sqlite3_initialize() done */

static bool prepare(const char *sql, sqlite3_stmt **st)
{
    return sqlite3_prepare_v2(db, sql, -1, st, NULL) == SQLITE_OK;
}

/* run a statement that returns no rows, then make it reusable */
static bool step_done(sqlite3_stmt *st)
{
    int rc = sqlite3_step(st);
    (void)sqlite3_reset(st);
    return rc == SQLITE_DONE;
}

bool reading_db_open(void *heap, uint32_t heap_bytes)
{
    if (started || heap == NULL || heap_bytes == 0U) {
        return false;
    }
    if (sqlite3_config(SQLITE_CONFIG_HEAP, heap, (int)heap_bytes, READING_DB_MIN_ALLOC) != SQLITE_OK) {
        return false;
    }
    if (sqlite3_initialize() != SQLITE_OK) {
        return false;
    }
    started = true;
    heap_size = heap_bytes;
    sqlite3_int64 cur = 0;
    sqlite3_int64 peak = 0;
    (void)sqlite3_status64(SQLITE_STATUS_MEMORY_USED, &cur, &peak, 1);   /* peak counts from here */

    if (sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK ||
        sqlite3_exec(db, SQL_SCHEMA, NULL, NULL, NULL) != SQLITE_OK ||
        !prepare(SQL_INSERT, &st_insert) || !prepare(SQL_PRUNE, &st_prune) ||
        !prepare(SQL_SUMMARY, &st_summary)) {
        reading_db_close();
        return false;
    }
    return true;
}

bool reading_db_insert(const reading_t *r)
{
    if (st_insert == NULL || r == NULL) {
        return false;
    }
    (void)sqlite3_bind_int64(st_insert, 1, (sqlite3_int64)r->seq);
    (void)sqlite3_bind_int(st_insert, 2, (int)r->node);
    (void)sqlite3_bind_int(st_insert, 3, (int)r->status);
    (void)sqlite3_bind_int(st_insert, 4, (int)r->value_centi);
    (void)sqlite3_bind_int64(st_insert, 5, (sqlite3_int64)r->timestamp_ms);
    if (!step_done(st_insert)) {
        return false;
    }
    /* rowids count up from 1, so rows with id <= last - MAX are the surplus oldest ones */
    sqlite3_int64 last = sqlite3_last_insert_rowid(db);
    if (last > (sqlite3_int64)READING_DB_MAX_ROWS) {
        (void)sqlite3_bind_int64(st_prune, 1, last - (sqlite3_int64)READING_DB_MAX_ROWS);
        return step_done(st_prune);
    }
    return true;
}

bool reading_db_summary(reading_db_summary_t *s)
{
    if (st_summary == NULL || s == NULL) {
        return false;
    }
    int rc = sqlite3_step(st_summary);
    if (rc == SQLITE_ROW) {
        /* aggregates of an empty table are NULL; sqlite3_column_*() reads NULL as 0 */
        s->rows      = (uint32_t)sqlite3_column_int64(st_summary, 0);
        s->errors    = (uint32_t)sqlite3_column_int64(st_summary, 1);
        s->min_centi = (int32_t)sqlite3_column_int(st_summary, 2);
        s->max_centi = (int32_t)sqlite3_column_int(st_summary, 3);
        s->avg_centi = (int32_t)sqlite3_column_int(st_summary, 4);
        s->first_seq = (uint32_t)sqlite3_column_int64(st_summary, 5);
        s->last_seq  = (uint32_t)sqlite3_column_int64(st_summary, 6);
    }
    (void)sqlite3_reset(st_summary);
    return rc == SQLITE_ROW;
}

void reading_db_stats(reading_db_stats_t *s)
{
    sqlite3_int64 cur = 0;
    sqlite3_int64 peak = 0;
    if (s == NULL) {
        return;
    }
    (void)sqlite3_status64(SQLITE_STATUS_MEMORY_USED, &cur, &peak, 0);
    s->heap_size = heap_size;
    s->heap_used = (uint32_t)cur;
    s->heap_peak = (uint32_t)peak;
}

void reading_db_close(void)
{
    (void)sqlite3_finalize(st_insert);      /* NULL is a no-op */
    (void)sqlite3_finalize(st_prune);
    (void)sqlite3_finalize(st_summary);
    st_insert = st_prune = st_summary = NULL;
    if (db != NULL) {
        (void)sqlite3_close(db);
        db = NULL;
    }
    if (started) {
        (void)sqlite3_shutdown();
        started = false;
    }
    heap_size = 0U;
}
