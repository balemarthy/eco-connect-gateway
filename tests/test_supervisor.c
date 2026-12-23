/*
 * Host tests: supervisor window check (app/core/sup_window.h).
 *
 * The race these tests pin down: the supervisor samples `now`, gets preempted,
 * a tick passes and a task checks in, so that task's `last` is newer than `now`.
 * The old check `(now - last) > window` wrapped and reported a false miss.
 */
#include "sup_window.h"
#include "test_util.h"

#define W 3000U   /* window in ticks, as for the tcpip entry (3000 ms at 1 kHz) */

/* the supervisor's pass, as in supervisor.c: one sample of now, then the table walk */
typedef struct {
    uint32_t last;
    uint32_t window;
} entry_t;

static int count_missed(uint32_t now, const entry_t *e, unsigned n)
{
    int missed = 0;
    for (unsigned i = 0U; i < n; i++) {
        if (sup_window_missed(now, e[i].last, e[i].window)) {
            missed++;
        }
    }
    return missed;
}

static void ordinary_cases(void)
{
    CHECK(!sup_window_missed(1000U, 1000U, W));        /* just checked in */
    CHECK(!sup_window_missed(4000U, 1000U, W));        /* exactly at the window edge */
    CHECK(sup_window_missed(4001U, 1000U, W));         /* one tick past it */
    CHECK(sup_window_missed(100000U, 1000U, W));       /* long silence */
    CHECK(!sup_window_missed(0U, 0U, 0U));             /* zero window, zero elapsed */
    CHECK(sup_window_missed(1U, 0U, 0U));              /* zero window, one tick */
}

/* the bug: a check-in that lands after `now` was sampled */
static void last_ahead_of_now_is_fresh(void)
{
    CHECK(!sup_window_missed(1000U, 1001U, W));        /* one tick ahead: the usual race */
    CHECK(!sup_window_missed(1000U, 1005U, W));        /* a few ticks of preemption */
    CHECK(!sup_window_missed(1000U, 1000U + W, W));    /* as far ahead as a whole window */
    CHECK(!sup_window_missed(0U, 1U, 0U));             /* even with a zero window */
}

/* the counter wraps after 2^32 ticks (about 49.7 days at 1 kHz) */
static void across_tick_wraparound(void)
{
    CHECK(!sup_window_missed(200U, 4294967000U, W));   /* 496 ticks elapsed across the wrap */
    CHECK(sup_window_missed(5000U, 4294967000U, W));   /* 5296 elapsed across the wrap: missed */
    CHECK(!sup_window_missed(0U, 4294967295U, W));     /* last one tick before the wrap, now = 0 */
    CHECK(!sup_window_missed(4294967295U, 0U, W));     /* now just before the wrap, last just after: ahead */
    CHECK(!sup_window_missed(4294967295U, 1U, W));     /* two ticks ahead across the wrap */
    CHECK(!sup_window_missed(4294967290U, 4294967295U, W)); /* last ahead just before the wrap */
    CHECK(!sup_window_missed(3U, 7U, W));              /* last ahead just after the wrap */
}

/* the split point between "behind" and "ahead" */
static void half_range_boundary(void)
{
    uint32_t big = (uint32_t)SUP_WINDOW_MAX_TICKS;     /* largest window the rule supports */
    CHECK(!sup_window_missed(big, 0U, big));           /* elapsed 2^31-1, window 2^31-1 */
    CHECK(sup_window_missed(big, 0U, big - 1U));       /* elapsed 2^31-1, one over */
    CHECK(!sup_window_missed(big + 1U, 0U, 0U));       /* elapsed 2^31 reads as "ahead" */
}

/* a whole pass with the interleaving that tripped the old code */
static void preempted_pass(void)
{
    entry_t table[3] = {
        {.last = 9800U, .window = 2000U},   /* storage: quiet but inside its window */
        {.last = 9990U, .window = 1000U},   /* sensor */
        {.last = 9995U, .window = W},       /* tcpip */
    };
    uint32_t now = 10000U;                  /* supervisor samples the tick ... */
    table[1].last = 10001U;                 /* ... tick 10001 wakes the sensor, which checks in */
    table[2].last = 10001U;                 /* ... and the tcpip callback runs too */
    CHECK_EQ_INT(count_missed(now, table, 3U), 0);

    /* registering in step 2 stamps last with a tick newer than now: also fresh */
    entry_t fresh = {.last = now + 2U, .window = W};
    CHECK(!sup_window_missed(now, fresh.last, fresh.window));

    /* a task that really is stuck is still caught in the same pass */
    table[0].last = 7000U;                  /* 3000 ticks silent, window 2000 */
    CHECK_EQ_INT(count_missed(now, table, 3U), 1);
}

/* every offset of `last` around `now`, at several base points including the wrap */
static void sweep(void)
{
    static const uint32_t bases[] = {0U, 1U, 1000U, 2147483647U, 2147483648U, 4294964000U, 4294967295U};
    int bad = 0;
    for (unsigned b = 0U; b < sizeof bases / sizeof bases[0]; b++) {
        uint32_t now = bases[b];
        for (uint32_t ahead = 1U; ahead <= 2U * W; ahead++) {
            if (sup_window_missed(now, now + ahead, W)) {
                bad++;                      /* ahead must never count as missed */
            }
        }
        for (uint32_t behind = 0U; behind <= 2U * W; behind++) {
            bool want = behind > W;
            if (sup_window_missed(now, now - behind, W) != want) {
                bad++;
            }
        }
    }
    CHECK_EQ_INT(bad, 0);
}

int main(void)
{
    RUN(ordinary_cases);
    RUN(last_ahead_of_now_is_fresh);
    RUN(across_tick_wraparound);
    RUN(half_range_boundary);
    RUN(preempted_pass);
    RUN(sweep);
    TEST_SUMMARY("test_supervisor");
}
