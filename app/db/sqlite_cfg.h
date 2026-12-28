/*
 * SQLite compile-time options for make SQLITE=1.
 *
 * Forced into third_party/sqlite/sqlite3.c with gcc -include (Makefile), and included
 * by our files before sqlite3.h, so library and callers see the same settings.
 * The vendored sqlite3.c itself is never edited (third_party/README.md).
 *
 * Only options that work on the amalgamation are used. Options that change the SQL
 * grammar (SQLITE_OMIT_WINDOWFUNC, _CTE, _TRIGGER, _VIEW, ...) break the amalgamation
 * build: they need SQLite built from its canonical sources (note 23).
 */
#ifndef SQLITE_CFG_H
#define SQLITE_CFG_H

/* ---- platform: no OS layer of SQLite's own; app/db/sqlite_os.c registers our VFS */
#define SQLITE_OS_OTHER              1
#define SQLITE_THREADSAFE            0   /* only the storage task calls SQLite */
#define SQLITE_TEMP_STORE            3   /* temporary tables and indices always in RAM */
#define SQLITE_MAX_MMAP_SIZE         0

/* ---- memory: one fixed buffer (memsys5), no malloc() from the C library */
#define SQLITE_ENABLE_MEMSYS5        1
#define SQLITE_ZERO_MALLOC           1
#define SQLITE_DEFAULT_MEMSTATUS     1   /* keeps sqlite3_status64(): heap use for registry "db" */
#define SQLITE_DEFAULT_PAGE_SIZE     512 /* a 1 KB page + header would take a 2 KB memsys5 block */

/* ---- features this firmware does not use */
#define SQLITE_OMIT_LOAD_EXTENSION   1
#define SQLITE_OMIT_WAL              1
#define SQLITE_OMIT_SHARED_CACHE     1
#define SQLITE_OMIT_DEPRECATED       1
#define SQLITE_OMIT_PROGRESS_CALLBACK 1
#define SQLITE_OMIT_AUTHORIZATION    1
#define SQLITE_OMIT_COMPLETE         1
#define SQLITE_OMIT_DECLTYPE         1
#define SQLITE_OMIT_JSON             1
#define SQLITE_OMIT_TRACE            1
#define SQLITE_OMIT_UTF16            1
#define SQLITE_OMIT_INTEGRITY_CHECK  1
#define SQLITE_OMIT_GET_TABLE        1
#define SQLITE_OMIT_TCL_VARIABLE     1
#define SQLITE_OMIT_INCRBLOB         1
#define SQLITE_OMIT_AUTOINIT         1   /* reading_db_open() calls sqlite3_initialize() */
#define SQLITE_OMIT_LOCALTIME        1
/* Not SQLITE_OMIT_DATETIME_FUNCS: it keeps current_time/date/timestamp and builds them on
   the C library's gmtime() + strftime(), which pull newlib's malloc, time zone code and
   abort() into the image. SQLite's own date code needs none of that and was 2.9 KB smaller
   in flash (2026-12-28). "now" is the VFS's clock: the Unix epoch (app/db/sqlite_os.c). */
#define SQLITE_OMIT_AUTORESET        1
#define SQLITE_OMIT_LOOKASIDE        1
#define SQLITE_OMIT_BETWEEN_OPTIMIZATION 1
#define SQLITE_OMIT_LIKE_OPTIMIZATION 1
#define SQLITE_OMIT_OR_OPTIMIZATION  1
#define SQLITE_OMIT_XFER_OPT         1
#define SQLITE_OMIT_QUICKBALANCE     1
#define SQLITE_OMIT_BLOB_LITERAL     1
#define SQLITE_OMIT_HEX_INTEGER      1
#define SQLITE_OMIT_DESERIALIZE      1
#define SQLITE_OMIT_CASE_SENSITIVE_LIKE_PRAGMA 1
#define SQLITE_OMIT_SCHEMA_VERSION_PRAGMAS 1
#define SQLITE_OMIT_TEMPDB           1
#define SQLITE_OMIT_SEH              1
#define SQLITE_DQS                   0   /* "x" is always an identifier, never a string */
#define SQLITE_UNTESTABLE            1

/* No expression depth check: smaller code, but deep SQL could overflow the task stack.
   Safe here only because the firmware runs its own fixed SQL, never SQL it receives. */
#define SQLITE_MAX_EXPR_DEPTH        0

#endif /* SQLITE_CFG_H */
