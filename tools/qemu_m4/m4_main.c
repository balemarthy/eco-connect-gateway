/*
 * Measuring tool, not firmware: the readings-database workload of tests/test_db.c on an
 * emulated Cortex-M4 (QEMU mps2-an386), built with the firmware's CPU flags and SQLite options.
 * Prints the smallest SQLite heap that runs it and the stack it uses. Run: tools/qemu_m4/run.sh
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "reading_db.h"

extern void _start(void);
extern char __stack_top[];
void reset(void);
static void hang(void) { for (;;) { } }
__attribute__((section(".vectors"), used))
static void (*const vectors[16])(void) = { (void (*)(void))__stack_top, reset, hang, hang, hang, hang, hang };

void reset(void)
{
    *(volatile uint32_t *)0xE000ED88u |= (0xFu << 20);   /* CPACR: FPU on (hard-float code) */
    __asm volatile("dsb\n isb");
    _start();                                            /* newlib/rdimon crt0 -> main */
}

static _Alignas(8) unsigned char heap[128 * 1024];
static reading_db_stats_t last;

static int workload(uint32_t bytes, uint32_t rows)
{
    reading_db_summary_t s;
    if (!reading_db_open(heap, bytes)) { return 0; }
    int ok = 1;
    for (uint32_t i = 0; i < rows && ok; i++) {
        reading_t r; memset(&r, 0, sizeof r);
        r.seq = i; r.node = 1; r.value_centi = (int32_t)i; r.timestamp_ms = i * 2000u;
        ok = reading_db_insert(&r);
        if (ok && (i % 50u) == 0u) { ok = reading_db_summary(&s); }
    }
    ok = ok && reading_db_summary(&s);
    ok = ok && s.rows == (rows < READING_DB_MAX_ROWS ? rows : READING_DB_MAX_ROWS);
    reading_db_stats(&last);
    reading_db_close();
    return ok;
}

#define PAINT_BYTES (48u * 1024u)
int main(void)
{
    printf("sizeof(void*)=%u\n", (unsigned)sizeof(void *));
    unsigned kb;
    for (kb = 4; kb <= 128; kb++) { if (workload(kb * 1024u, 1000u)) { break; } }
    printf("smallest heap: %u KB, peak at that size %u B\n", kb, (unsigned)last.heap_peak);
    (void)workload(128u * 1024u, 1000u);
    printf("with 128 KB: peak %u B, in use at end %u B\n", (unsigned)last.heap_peak, (unsigned)last.heap_used);

    /* stack: paint below the current SP, run the workload, find the deepest touched byte */
    uint32_t sp; __asm volatile("mov %0, sp" : "=r"(sp));
    volatile uint8_t *lo = (volatile uint8_t *)(sp - PAINT_BYTES);
    for (uint32_t i = 0; i < PAINT_BYTES - 256u; i++) { lo[i] = 0xA5u; }
    int ok = workload(64u * 1024u, 1000u);
    uint32_t untouched = 0;
    while (untouched < PAINT_BYTES - 256u && lo[untouched] == 0xA5u) { untouched++; }
    printf("stack used by the workload: %u B (ok=%d)\n", (unsigned)(PAINT_BYTES - untouched), ok);
    return 0;
}
