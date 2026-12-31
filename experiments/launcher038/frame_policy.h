#ifndef SOP_FRAME_POLICY
#define SOP_FRAME_POLICY
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <stddef.h>

#define SOP_POLICY_MAGIC 0x3600faceu
#define SOP_NS_MS INT64_C(1000000)
#define SOP_FILM_TTL (650*SOP_NS_MS)
typedef struct {
    uint32_t magic;
    _Atomic int mode;             // 0 free, 20 sustained, 25 adaptive, 30 paced
    _Atomic int warm;             // light or higher, with hysteresis in the launcher
    _Atomic int64_t film_until;
    _Atomic int last_target;      // 0 free, -1 AvPlayer, 20 or 25 in gameplay
    _Atomic uint64_t submitted;
    _Atomic uint64_t decoded;
} SopPolicy;
static inline int sop_target(const SopPolicy *s,int64_t now) {
    if(!s || s->magic!=SOP_POLICY_MAGIC)return 0;
    if(atomic_load(&s->film_until)>now)return -1;
    int mode=atomic_load(&s->mode);
    if(mode==25)return atomic_load(&s->warm)?20:25;
    return mode==30?30:mode==20?20:0;
}
static inline int64_t sop_period(int hz) {
    return hz==30?INT64_C(33333333):hz==20?50000000:hz==25?40000000:0;
}
#ifndef SOP_TEST_TIME
static inline int64_t sop_now_ns(void) {
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (int64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static inline void sop_wait_ns(int64_t until) {
    struct timespec ts={(time_t)(until/1000000000),(long)(until%1000000000)};
    int e;
    do { e=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL); } while(e==EINTR);
}
#endif
typedef struct { int rate; int64_t last; } SopClock;
// Producers wait after a successful submit, without holding emulator locks.
// Only the presentation side needs a short correction for early GPU fences.
static inline void sop_tick(SopClock *c,int hz,int present) {
    int64_t period=sop_period(hz);
    if(!period){c->rate=hz;c->last=0;return;}
    int64_t now=sop_now_ns();
    if(hz==30){
        // Absorb small scheduling errors without accumulating delay. After a
        // slow frame, never demand a burst of short frames to repay the debt.
        int64_t due = c->last + period;
        if(c->rate!=hz || !c->last || now<c->last || now>due+4000000) {
            c->last=now;
        } else {
            // Bound the second wait when running below budget. Do not hold
            // the Android buffer across another whole frame.
            if(present && due>now+8000000)due=now+8000000;
            if(now<due)sop_wait_ns(due);
            int64_t woke=sop_now_ns();
            c->last=(woke<due || woke>due+4000000)?woke:due;
        }
        c->rate=hz;
        return;
    }
    int64_t due=now;
    if(c->rate==hz && c->last>0 && now>=c->last && now-c->last<period) {
        due=c->last+period;
        const int64_t cap=hz==20?24000000:12000000;
        if(present && due-now>cap)due=now+cap;
        sop_wait_ns(due);
        int64_t wake=sop_now_ns();
        if(wake-due>1000000 || wake<due)due=wake;
    }
    c->rate=hz;c->last=due;
}
#endif
