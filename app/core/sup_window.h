/*
 * Supervisor window check, kept apart from supervisor.c so the host tests can
 * run it without FreeRTOS.
 *
 * The supervisor samples `now` once per pass and then walks the check-in
 * table. The supervisor runs at the lowest priority, so between the sample
 * and the walk a tick can pass and a task can check in, or a new task can
 * register. That task's `last` is then newer than `now`, and the plain
 * unsigned `now - last` wraps to about 4.29 billion: a false "missed" that
 * trips the supervisor and lets the watchdog reset the board.
 *
 * The tick that wakes a delayed task is exactly such a boundary, so a task
 * that blocks in vTaskDelay() and then checks in is the likely trigger.
 *
 * Rule used here: the elapsed time is `now - last` modulo 2^32, as before
 * (correct across tick wraparound). A result in the upper half of the range
 * means `last` is ahead of `now`, and that entry is treated as fresh.
 * This holds while every window is below 2^31 ticks (about 24.8 days at
 * 1 kHz); real windows are a few seconds.
 */
#ifndef SUP_WINDOW_H
#define SUP_WINDOW_H

#include <stdbool.h>
#include <stdint.h>

#define SUP_WINDOW_MAX_TICKS 0x7FFFFFFFUL

/* true when the task that last checked in at `last` has been silent longer than `window` */
static inline bool sup_window_missed(uint32_t now, uint32_t last, uint32_t window)
{
    uint32_t elapsed = now - last;
    if (elapsed > SUP_WINDOW_MAX_TICKS) {
        return false;               /* last is newer than now: checked in after the sample */
    }
    return elapsed > window;
}

#endif /* SUP_WINDOW_H */
