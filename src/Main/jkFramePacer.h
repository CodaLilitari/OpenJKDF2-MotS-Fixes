#ifndef JK_FRAME_PACER_H
#define JK_FRAME_PACER_H
#include <stdint.h>

/* The deadline uses microseconds multiplied by the cap. One period is
 * exactly 1,000,000 units even when the rate does not divide the clock.
 * This schedules a real update. It never supplies a synthetic time delta. */
typedef struct jkFramePacer {
    uint64_t deadline;
    uint64_t previousUs;
    int rate;
} jkFramePacer;

static inline int jkFramePacer_Due(jkFramePacer *p, uint64_t nowUs, int rate)
{
    const uint64_t period = 1000000;
    const uint64_t now = nowUs * (uint64_t)rate;
    if (p->rate != rate || nowUs < p->previousUs) {
        p->rate = rate;
        p->deadline = now;
    }
    p->previousUs = nowUs;
    if (now < p->deadline)
        return 0;

    /* Retain small timing errors, but never repay a stall with rapid ticks. */
    if (now - p->deadline > period / 4)
        p->deadline = now;
    p->deadline += period;
    return 1;
}
#endif
