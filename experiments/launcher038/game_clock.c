/* SOP only. Forward the real imports and change no guest return values.
 * Only calls that submit a flip may sleep. Never block a codec callback. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef SOP_TEST_TIME
#include <pthread.h>
#include <unistd.h>
#include <sys/mman.h>
#include "runtime.h"
#include "gpu/bbgpu.h"
#endif
#include "frame_policy.h"
static SopPolicy *game_clock;
#ifndef SOP_TEST_TIME
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void game_setup(void) {
    const char *v=getenv("SOP_CLOCK_FD");
    if(!v || !*v)return;
    char *end; long fd=strtol(v,&end,10);
    if(*end || fd<3 || fd>INT32_MAX)return;
    void *p=mmap(NULL,sizeof(SopPolicy),PROT_READ|PROT_WRITE,MAP_SHARED,(int)fd,0);
    close((int)fd);
    if(p==MAP_FAILED)return;
    if(((SopPolicy*)p)->magic!=SOP_POLICY_MAGIC) {munmap(p,sizeof(SopPolicy));return;}
    game_clock=p;
}
#endif

static _Atomic uintptr_t film_owner;
static _Atomic uintptr_t get_video,stop_video,close_video,pause_video,submit,flip;
static atomic_flag busy=ATOMIC_FLAG_INIT;
static SopClock producer;
static ABI bool movie_data(void *player,void *info) {
    typedef bool (ABI *Get)(void*,void*);
    bool ok=((Get)atomic_load(&get_video))(player,info);
    if(ok){
        atomic_store(&film_owner,(uintptr_t)player);
        atomic_store(&game_clock->film_until,sop_now_ns()+SOP_FILM_TTL);
        atomic_fetch_add(&game_clock->decoded,1);
    }
    return ok;
}
static int32_t movie_end(void *player,uintptr_t f){
    typedef int32_t (ABI *End)(void*);
    int32_t result=((End)f)(player);
    uintptr_t expected=(uintptr_t)player;
    if(!result && atomic_compare_exchange_strong(&film_owner,&expected,0))
        atomic_store(&game_clock->film_until,0);
    return result;
}
static ABI int32_t movie_stop(void *p){return movie_end(p,atomic_load(&stop_video));}
static ABI int32_t movie_pause(void *p){return movie_end(p,atomic_load(&pause_video));}
static ABI int32_t movie_close(void *p){return movie_end(p,atomic_load(&close_video));}

static void frame_submitted(void){
    atomic_fetch_add(&game_clock->submitted,1);
    if(atomic_flag_test_and_set(&busy))return;
    int hz=sop_target(game_clock,sop_now_ns());
    int last=atomic_exchange(&game_clock->last_target,hz);
    if(hz!=last)fprintf(stderr,"SOP clock: %s target=%d decoded=%llu\n",
        hz<0?"AvPlayer":"game",hz<0?0:hz,(unsigned long long)atomic_load(&game_clock->decoded));
    sop_tick(&producer,hz,0);
    atomic_flag_clear(&busy);
}
typedef int32_t (ABI *Submit)(uint32_t,uint32_t,uint32_t**,uint32_t*,uint32_t**,uint32_t*,uint32_t,uint32_t,uint32_t,int64_t);
static ABI int32_t game_submit(uint32_t workload,uint32_t count,uint32_t **d,uint32_t *ds,
                         uint32_t **c,uint32_t *cs,uint32_t handle,uint32_t slot,uint32_t mode,int64_t arg){
    int32_t rc=((Submit)atomic_load(&submit))(workload,count,d,ds,c,cs,handle,slot,mode,arg);
    if(!rc)frame_submitted();
    return rc;
}
static ABI int32_t video_flip(int handle,int slot,int mode,int64_t arg){
    typedef int32_t (ABI *Flip)(int,int,int,int64_t);
    int32_t rc=((Flip)atomic_load(&flip))(handle,slot,mode,arg);
    if(!rc)frame_submitted();
    return rc;
}
uintptr_t sop_clock_resolve(const char *name){
    uintptr_t real=bbgpu_resolve(name);
    if(!real)return 0;
#ifndef SOP_TEST_TIME
    pthread_once(&once,game_setup);
#endif
    if(!game_clock)return real;
#define BIND(nid,storage,fn) if(!strcmp(name,nid)){ atomic_store(&storage,real);return (uintptr_t)&fn; }
    BIND("JdksQu8pNdQ#d#e",get_video,movie_data)
    BIND("ZC17w3vB5Lo#d#e",stop_video,movie_stop)
    BIND("NkJwDzKmIlw#d#e",close_video,movie_close)
    BIND("9y5v+fGN4Wk#d#e",pause_video,movie_pause)
    BIND("Ga6r7H6Y0RI#B#C",submit,game_submit)
    BIND("U46NwOiJpys#a#b",flip,video_flip)
#undef BIND
    return real;
}
