/*
 * SQLite OS layer for make SQLITE=1 (SQLITE_OS_OTHER): a VFS that opens no files.
 *
 * The database is ":memory:" and temporary storage is RAM (SQLITE_TEMP_STORE 3), so
 * SQLite never asks this VFS to open a file. sqlite3_open() still needs a default VFS,
 * for the few calls below. A VFS with files (on FatFs or LittleFS) is a later step.
 *
 * Pure C, no FreeRTOS: the host test (tests/test_db.c) links the same file.
 */
#include <stddef.h>
#include <string.h>

#include "sqlite_cfg.h"
#include "sqlite3.h"

static int vfs_open(sqlite3_vfs *vfs, sqlite3_filename name, sqlite3_file *file, int flags, int *out_flags)
{
    (void)vfs;
    (void)name;
    (void)flags;
    (void)out_flags;
    file->pMethods = NULL;             /* tells SQLite there is nothing to close */
    return SQLITE_CANTOPEN;
}

static int vfs_delete(sqlite3_vfs *vfs, const char *name, int sync_dir)
{
    (void)vfs;
    (void)name;
    (void)sync_dir;
    return SQLITE_IOERR_DELETE;
}

static int vfs_access(sqlite3_vfs *vfs, const char *name, int flags, int *res)
{
    (void)vfs;
    (void)name;
    (void)flags;
    *res = 0;                          /* no file exists */
    return SQLITE_OK;
}

static int vfs_full_pathname(sqlite3_vfs *vfs, const char *name, int n_out, char *out)
{
    (void)vfs;
    sqlite3_snprintf(n_out, out, "%s", name);
    return SQLITE_OK;
}

/* Not random: there is no entropy source here. SQLite only uses it for a random rowid
   once the largest rowid is taken, and for temporary file names (never used here). */
static int vfs_randomness(sqlite3_vfs *vfs, int n, char *out)
{
    static unsigned int x = 0x2545F491u;
    (void)vfs;
    for (int i = 0; i < n; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        out[i] = (char)(x & 0xFFu);
    }
    return n;
}

/* SQLite sleeps only in a busy handler; one task owns the database, so it never waits. */
static int vfs_sleep(sqlite3_vfs *vfs, int microseconds)
{
    (void)vfs;
    (void)microseconds;
    return 0;
}

/* No real-time clock: "now" is the Unix epoch (1970-01-01) as a Julian day. */
static int vfs_current_time(sqlite3_vfs *vfs, double *jd)
{
    (void)vfs;
    *jd = 2440587.5;
    return SQLITE_OK;
}

static int vfs_current_time_int64(sqlite3_vfs *vfs, sqlite3_int64 *jd_ms)
{
    (void)vfs;
    *jd_ms = (sqlite3_int64)210866760000000LL;
    return SQLITE_OK;
}

static int vfs_get_last_error(sqlite3_vfs *vfs, int n, char *buf)
{
    (void)vfs;
    if (n > 0) {
        buf[0] = '\0';
    }
    return 0;
}

static sqlite3_vfs eco_vfs = {
    .iVersion          = 2,
    .szOsFile          = (int)sizeof(sqlite3_file),
    .mxPathname        = 64,
    .zName             = "eco-mem",
    .xOpen             = vfs_open,
    .xDelete           = vfs_delete,
    .xAccess           = vfs_access,
    .xFullPathname     = vfs_full_pathname,
    .xRandomness       = vfs_randomness,
    .xSleep            = vfs_sleep,
    .xCurrentTime      = vfs_current_time,
    .xGetLastError     = vfs_get_last_error,
    .xCurrentTimeInt64 = vfs_current_time_int64,
};

/* Called by sqlite3_initialize() / sqlite3_shutdown() (SQLITE_OS_OTHER). */
int sqlite3_os_init(void)
{
    return sqlite3_vfs_register(&eco_vfs, 1);
}

int sqlite3_os_end(void)
{
    return SQLITE_OK;
}
