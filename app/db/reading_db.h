/*
 * Readings database for make SQLITE=1: the last READING_DB_MAX_ROWS readings in an
 * in-memory SQLite table, queried with SQL.
 *
 *   CREATE TABLE readings(id INTEGER PRIMARY KEY, seq INTEGER, node INTEGER,
 *                         status INTEGER, value INTEGER, t_ms INTEGER)
 *
 * value is the reading in 0.01 degC (reading_t.value_centi). Nothing survives a reset:
 * the database lives in RAM until a VFS with files exists (app/db/sqlite_os.c).
 *
 * Not thread-safe (SQLITE_THREADSAFE 0): call it from one task only. In the firmware that
 * is the storage task; other tasks go through storage_call(). Pure C, no FreeRTOS, so the
 * host test (tests/test_db.c) runs the same code with the same SQLite options.
 */
#ifndef READING_DB_H
#define READING_DB_H

#include <stdbool.h>
#include <stdint.h>

#include "readings.h"

#ifndef READING_DB_MAX_ROWS
#define READING_DB_MAX_ROWS   256U    /* oldest rows are deleted beyond this */
#endif
#ifndef READING_DB_HEAP_BYTES
/* SQLite's whole heap (memsys5). The workload in tests/test_db.c (1000 inserts, kept to 256
   rows) needed 37 KB at least on a Cortex-M4 (QEMU mps2-an386, 2026-12-28); 48 KB gives margin. */
#define READING_DB_HEAP_BYTES (48U * 1024U)
#endif
#define READING_DB_MIN_ALLOC  32       /* memsys5 smallest block, a power of two */

typedef struct {
    uint32_t rows;
    uint32_t errors;        /* rows with status != READING_OK */
    int32_t  min_centi;
    int32_t  max_centi;
    int32_t  avg_centi;     /* rounded */
    uint32_t first_seq;
    uint32_t last_seq;
} reading_db_summary_t;

typedef struct {
    uint32_t heap_size;     /* bytes given to reading_db_open() */
    uint32_t heap_used;     /* now, in memsys5 blocks (powers of two) */
    uint32_t heap_peak;     /* highest since reading_db_open() */
} reading_db_stats_t;

/* heap: buffer for SQLite's allocator, 8-byte aligned, used until reading_db_close().
   Configures and starts SQLite, opens ":memory:", creates the table. */
bool reading_db_open(void *heap, uint32_t heap_bytes);
bool reading_db_insert(const reading_t *r);
bool reading_db_summary(reading_db_summary_t *s);    /* rows == 0: other fields are 0 */
void reading_db_stats(reading_db_stats_t *s);
/* Closes the database and shuts SQLite down; reading_db_open() may be called again. */
void reading_db_close(void);

#endif /* READING_DB_H */
