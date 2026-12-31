// Drive the actual import adapters, producer and display clock with simulated time.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define ABI
#define SOP_TEST_TIME
static int64_t clock_ns=1000000000;
static int waits,ok=1,res=0;
static int64_t sop_now_ns(void){return clock_ns;}
static void sop_wait_ns(int64_t until){assert(until>=clock_ns);clock_ns=until;waits++;}
static uintptr_t bbgpu_resolve(const char *name);
#include "../game_clock.c"

static void *const video=(void*)(uintptr_t)0x100;
static bool data(void *handle,void *info){assert(handle==video && info==(void*)2);return ok;}
static int32_t stop(void *h){assert(h==video||h==(void*)4);return res;}
static int32_t flip_impl(int h,int slot,int mode,int64_t arg){
    assert(h==4 && slot==2 && mode==1 && arg==INT64_C(0x1122334455));return res;
}
static int32_t gnm_impl(uint32_t work,uint32_t n,uint32_t **d,uint32_t *ds,uint32_t **c,
                 uint32_t *cs,uint32_t h,uint32_t slot,uint32_t mode,int64_t arg){
    assert(work==8 && n==3 && !d && !ds && !c && !cs);
    return flip_impl(h,slot,mode,arg);
}
static uintptr_t bbgpu_resolve(const char *name){
    if(!strcmp(name,"absent"))return 0;
    if(strstr(name,"JdksQu8p"))return (uintptr_t)data;
    if(strstr(name,"Ga6r7H6"))return (uintptr_t)gnm_impl;
    if(strstr(name,"U46NwOi"))return (uintptr_t)flip_impl;
    return (uintptr_t)stop;
}
int main(void){
    SopPolicy state={.magic=SOP_POLICY_MAGIC,.mode=20};
    SopClock display={0};
    const char *id="JdksQu8pNdQ#d#e";
    assert(sop_clock_resolve(id)==(uintptr_t)data);
    game_clock=&state;
    assert(!sop_clock_resolve("absent"));
    assert(sop_clock_resolve("unknown")==(uintptr_t)stop);
    bool (*get)(void*,void*)=(void*)sop_clock_resolve(id);
    int32_t (*finish)(void*)=(void*)sop_clock_resolve("NkJwDzKmIlw#d#e");
    int32_t (*pause)(void*)=(void*)sop_clock_resolve("9y5v+fGN4Wk#d#e");
    int32_t (*halt)(void*)=(void*)sop_clock_resolve("ZC17w3vB5Lo#d#e");
    int32_t (*single)(int,int,int,int64_t)=(void*)sop_clock_resolve("U46NwOiJpys#a#b");
    Submit multi=(Submit)sop_clock_resolve("Ga6r7H6Y0RI#B#C");
#define SINGLE() single(4,2,1,INT64_C(0x1122334455))
#define MULTI() multi(8,3,NULL,NULL,NULL,NULL,4,2,1,INT64_C(0x1122334455))
    assert(!SINGLE());
    assert(!MULTI());
    assert(clock_ns==1050000000 && waits==1);
    res=-8;assert(SINGLE()==-8 && MULTI()==-8 && waits==1 && state.submitted==2);
    res=0;ok=0;assert(!get(video,(void*)2) && sop_target(game_clock,clock_ns)==20);
    ok=1;
    for(int r=0;r<2;r++){
        int64_t start=clock_ns;
        int before=waits;
        int frames=r?3032:900;
        for(int i=0;i<frames;i++){
            assert(get(video,(void*)2));
            assert(!MULTI());
            sop_tick(&display,sop_target(game_clock,clock_ns),1);
            clock_ns+=r?33366667:33333333;
            assert(state.last_target==-1);
        }
        assert(waits==before);
        printf("%d movie frames %.6f s, extra waits=%d\n",frames,(clock_ns-start)/1e9,waits-before);
        assert(!finish((void*)4) && sop_target(game_clock,clock_ns)==-1);
        res=-1;assert(halt(video)==-1 && sop_target(game_clock,clock_ns)==-1);
        res=0;assert(!halt(video) && sop_target(game_clock,clock_ns)==20);
        assert(!MULTI() && waits==before); // no debt after video
        assert(!MULTI() && waits==before+1);
    }
    assert(get(video,(void*)2));assert(!pause(video));
    assert(sop_target(game_clock,clock_ns)==20);
    assert(get(video,(void*)2));assert(!finish(video));
    assert(sop_target(game_clock,clock_ns)==20);
    assert(get(video,(void*)2));
    clock_ns+=SOP_FILM_TTL+1;
    assert(sop_target(game_clock,clock_ns)==20);
    state.mode=25;
    int64_t cold=clock_ns;
    assert(!MULTI());assert(!SINGLE());
    assert(clock_ns==cold+40000000);
    state.warm=1;
    assert(!SINGLE());assert(!MULTI());
    assert(clock_ns==cold+90000000);
    state.mode=0;assert(!MULTI());assert(!SINGLE());
    assert(clock_ns==cold+90000000);
    state.mode=30;state.warm=1;
    assert(sop_target(&state,clock_ns)==30);
    assert(!MULTI());int64_t begin=clock_ns;
    for(int i=0;i<300;i++){
        clock_ns+=i%2?32500000:34000000;
        assert(!SINGLE());
    }
    assert(clock_ns==begin+300*INT64_C(33333333));
    int prior=waits;
    clock_ns+=75000000;assert(!SINGLE());assert(prior==waits);
    assert(get(video,(void*)2));assert(!MULTI());assert(prior==waits);
    assert(!halt(video));assert(!SINGLE());assert(prior==waits);
    assert(sop_target(&state,clock_ns)==30);
    sop_tick(&display,30,1);int64_t shown=clock_ns;
    clock_ns+=8000000;sop_tick(&display,30,1);assert(clock_ns==shown+16000000);
    puts("30 FPS, jitter, slow frames, video exit, bounded presenter: PASS");
    puts("cinema, pause, skip, end, stale decoder, thermal, manual, failed imports/submits: PASS");
}
