// Deterministic time source. Check the Android present path without sleeps.
#include <assert.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <stddef.h>
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif
#ifndef TIMER_ABSTIME
#define TIMER_ABSTIME 1
#endif
#define MS 1000000LL
static int64_t now, wake_late;
static int intr;
static int fake_time(int id, struct timespec *t) {
    assert(id==CLOCK_MONOTONIC);
    t->tv_sec=now/1000000000; t->tv_nsec=now%1000000000;
    return 0;
}
static int fake_sleep(int id,int mode,const struct timespec *t,struct timespec *rem) {
    assert(id==CLOCK_MONOTONIC && mode==TIMER_ABSTIME && !rem);
    if (intr) { intr=0; return EINTR; }
    int64_t target=(int64_t)t->tv_sec*1000000000+t->tv_nsec;
    assert(target>=now && target-now<=24*MS);
    now=target+wake_late;
    return 0;
}
#define clock_gettime fake_time
#define clock_nanosleep fake_sleep
#include "../pace20.h"
int main(void) {
    int64_t last=0;
    now=980*MS; sop_pace20(&last); assert(last==980*MS);
    now+=32*MS;intr=1; sop_pace20(&last); assert(now==1030*MS && last==now && !intr);
    now+=1*MS; sop_pace20(&last); assert(now==1055*MS && last==now);
    now+=78*MS; sop_pace20(&last); assert(now==1133*MS && last==now);
    now+=41*MS; wake_late=3*MS; sop_pace20(&last); assert(now==1186*MS && last==now);
    now+=15*MS; last=0; sop_pace20(&last); assert(now==1201*MS && last==now);
    for (int64_t dt=0;dt<=500*MS;dt+=1000) {
        int64_t gap=sop_deadline20(last+dt,last)-last-dt;
        assert(gap>=0 && gap<=24*MS);
        if (dt>=50*MS) assert(gap==0);
    }
    return 0;
}
