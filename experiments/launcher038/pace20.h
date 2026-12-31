#ifndef SOP_PACE20_H
#define SOP_PACE20_H
#include <stdint.h>
#include <time.h>
#include <errno.h>

/* VideoOut limits production to 20 FPS. GPU fences can still signal in pairs.
 * Only hold an early presentation, and for less than half a frame. Never
 * queue another image, change the game clock or try to repay missed frames. */
static inline int64_t sop_deadline20(int64_t now, int64_t prev) {
    const int64_t period = 50000000, max_wait = 24000000;
    if (prev <= 0 || now < prev || now - prev >= period) return now;
    return prev + period < now + max_wait ? prev + period : now + max_wait;
}
static inline int64_t sop_now_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static inline void sop_pace20(int64_t *prev) {
    int64_t now = sop_now_ns();
    int64_t due = sop_deadline20(now, *prev);
    if (due > now) {
        struct timespec until = { (time_t)(due/1000000000), (long)(due%1000000000) };
        int rc;
        do {
            rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, NULL);
        } while (rc == EINTR);
        int64_t wake = sop_now_ns();
        if (rc || wake - due > 1000000) due = wake;
    }
    *prev = due;
}
#endif
