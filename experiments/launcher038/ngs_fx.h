#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Helpers run under g_ngs2_lock. Guest parameter arrays are copied immediately.
   No per-sample allocation, locking, logging, trig or guest memory access. */
static int fx_enabled(void) {
    static int state;
    if(!state){const char *s=getenv("SOP_NGS_FX");state=(s&&s[0]=='1')?2:1;}
    return state==2;
}
static float fx_clamp(float x,float lo,float hi){return fminf(hi,fmaxf(lo,x));}
static float fx_float(const uint8_t *p){ float x;memcpy(&x,p,4);return x; }
static uint32_t fx_uint(const uint8_t *p){ uint32_t x;memcpy(&x,p,4);return x; }
/* NGS2 accepts arrays on the guest thread stack too. These are valid
   pointers outside the emulated heap table. Use a checked, bounded copy of
   this process's own data instead of dereferencing an untrusted pointer. */
#ifdef __ANDROID__
#include <sys/uio.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
static int fx_snapshot(void *dst,uintptr_t ptr,size_t n){
    if(!dst||ptr<4096||ptr>UINTPTR_MAX-n||!n||n>192*1024)return 0;
#ifdef __ANDROID__
    struct iovec out={dst,n},in={(void *)ptr,n};
    return syscall(SYS_process_vm_readv,getpid(),&out,1,&in,1,0)==(ssize_t)n;
#else
    memcpy(dst,(void *)ptr,n);
    return 1;
#endif
}

static int fx_read_points(void *dst,uintptr_t ptr,size_t n){
    return n<=256 && fx_snapshot(dst,ptr,n);
}

typedef struct {uint32_t curve,duration;float height;} FxPoint;
typedef struct {
    FxPoint point[16];
    uint32_t attack,total,index,left;
    int release;
    float gain,delta;
} FxEnvelope;
static void fx_start(FxEnvelope *e){
    e->release=0;e->index=0;e->left=0;e->gain=e->attack?0.f:1.f;
}
static int fx_config_envelope(FxEnvelope *e,const uint8_t *body){
    uint32_t a=fx_uint(body),r=fx_uint(body+4);
    if(a>16||r>16-a)return 0;
    uintptr_t addr;memcpy(&addr,body+8,sizeof(addr));
    FxEnvelope next={0};next.attack=a;next.total=a+r;
    if(next.total){
        size_t n=next.total*sizeof(FxPoint);
        if(!fx_read_points(next.point,addr,n))return 0;
        for(unsigned i=0;i<next.total;i++){
            FxPoint p=next.point[i];
            if(!isfinite(p.height)||p.height<0||p.height>4||p.duration>4800000)return 0;
        }
    }
    fx_start(&next);*e=next;
    return 1;
}
static int fx_release(FxEnvelope *e){
    if(e->total==e->attack || (e->total==e->attack+1 && !e->point[e->attack].duration))return 0;
    if(!e->release){e->release=1;e->index=e->attack;e->left=0;}
    return 1;
}
/* Linear approximation, durations in output frames. Unknown curve shapes are not inferred. */
static int fx_envelope(FxEnvelope *e,float *buf,unsigned frames,unsigned ch){
    unsigned limit=e->release?e->total:e->attack;
    if(!e->release && !e->left && e->index==limit && e->gain==1.f)return 0;
    for(unsigned i=0;i<frames;i++){
        while(!e->left && e->index<limit){
            FxPoint p=e->point[e->index++];
            if(!p.duration){e->gain=p.height;continue;}
            e->left=p.duration;e->delta=(p.height-e->gain)/(float)p.duration;
        }
        if(e->left){
            e->gain+=e->delta;
            if(!--e->left)e->gain=e->point[e->index-1].height;
        }else if(e->release){
            memset(buf+(size_t)i*ch,0,(size_t)(frames-i)*ch*sizeof(float));return 1;
        }
        for(unsigned c=0;c<ch;c++)buf[(size_t)i*ch+c]*=e->gain;
    }
    return e->release&&!e->left&&e->index==limit;
}

/* Second-order Butterworth, transposed direct form II, LFE channel only. */
typedef struct {float b,a1,a2,z1,z2;unsigned cutoff;} FxLfe;
static void fx_lfe_set(FxLfe *f,unsigned hz,unsigned rate){
    if(!hz || hz<10 || hz>1000 || rate<4*hz){memset(f,0,sizeof(*f));return;}
    if(f->cutoff==hz)return;
    float k=tanf(3.14159265f*hz/rate),k2=k*k;
    float inv=1.f/(1.f+1.41421356f*k+k2);
    f->b=k2*inv;f->a1=2.f*(k2-1.f)*inv;f->a2=(1.f-1.41421356f*k+k2)*inv;
    f->cutoff=hz;
}
static void fx_lowpass(FxLfe *f,float *buf,unsigned frames,unsigned ch){
    if(!f->cutoff || ch<6)return;
    for(unsigned i=0;i<frames;i++){
        float *p=buf+(size_t)i*ch+3;
        float bx=f->b * (*p), y=bx+f->z1;
        f->z1=2.f*bx-f->a1*y+f->z2;f->z2=bx-f->a2*y;
        if(!isfinite(y)){f->z1=f->z2=y=0.f;}
        *p=y;
    }
}

typedef struct {
    float wet,dry;
    int32_t room,roomHF;
    uint32_t pattern;
    float decay,ratio;
    int32_t early;
    float earlyDelay;
    int32_t late;
    float lateDelay,diffusion,density,hfRef;
    uint32_t reserved[8];
} FxRoom;
_Static_assert(sizeof(FxRoom)==88,"I3DL2 parameter layout");
typedef struct {
    float data[32768],lines[4][4096],low[4];
    /* Small reflection cluster and two short all-pass sections. */
    unsigned er[4],ap_len[2],ap_idx[2];
    float ap[2][1024],ap_gain,early_mix,room_hf,room_pole,room_low;
    unsigned head,pos[4],len[4],earlyAt,lateAt;
    float early,late,dry,feedback[4],damping,spread;
} FxReverb;

/* Sampler slot 0, low-pass. The filter operates on resampled output, not
   the source sample rate. Keep history across grains, reset on voice reuse. */
typedef struct {
    float b,a1,a2,hz,q;
    float z1[8],z2[8];
    unsigned rate;
} FxFilter;
static int fx_filter_set(FxFilter *f,const uint8_t *body,unsigned rate){
    if(fx_uint(body)!=0)return 0;
    unsigned type=fx_uint(body+8);
    if(!type){memset(f,0,sizeof(*f));return 1;}
    float hz=fx_float(body+16),q=fx_float(body+20);
    if(type!=1 || fx_uint(body+12)!=0 || rate<8000 || rate>192000 ||
       !isfinite(hz)||!isfinite(q)||hz<10||hz>=.499f*rate||q<.1f||q>10.f){
        memset(f,0,sizeof(*f));return 0;
    }
    if(f->hz==hz&&f->rate==rate&&f->q==q)return 1;
    float k=tanf(3.14159265f*hz/rate),k2=k*k;
    float inv=1.f/(1.f+k/q+k2);
    f->b=k2*inv;f->a1=2.f*(k2-1.f)*inv;f->a2=(1.f-k/q+k2)*inv;
    f->hz=hz;f->rate=rate;f->q=q;
    return 1;
}
static void fx_filter(FxFilter *f,float *buf,unsigned frames,unsigned ch){
    if(!f->rate||ch>8)return;
    for(unsigned c=0;c<ch;c++){
        float z1=f->z1[c],z2=f->z2[c];
        for(unsigned i=0;i<frames;i++){
            float *v=buf+(size_t)i*ch+c;
            float x=f->b*(*v),y=x+z1;
            z1=2.f*x-f->a1*y+z2;z2=x-f->a2*y;
            if(!isfinite(y))z1=z2=y=0.f;
            *v=y;
        }
        f->z1[c]=z1;f->z2[c]=z2;
    }
}

typedef struct {
    FxFilter filter;
    FxEnvelope env;
    FxReverb *room;
    FxLfe lfe;
    float channel[8],peak;
    unsigned gainSet, meter, routing;
    float matrix[64];
} VoiceFx;
static void fx_reset(VoiceFx *fx){free(fx->room);memset(fx,0,sizeof(*fx));}
static float fx_level(int mb){
    return mb<=-10000?0.f:powf(10.f,fx_clamp((float)mb,-10000.f,1000.f)/2000.f);
}
/* Approximation for the two custom reverb sends used by SOP. Early tap plus
   four damped feedback delays. Process silent grains too, to preserve tails. */
static int fx_room_set(VoiceFx *fx,const uint8_t *body,unsigned rate){
    FxRoom p;memcpy(&p,body,sizeof(p));
    if(rate<8000||rate>96000||!isfinite(p.wet)||!isfinite(p.dry)||
       !isfinite(p.decay)||!isfinite(p.ratio)||!isfinite(p.earlyDelay)||
       !isfinite(p.lateDelay)||!isfinite(p.diffusion)||!isfinite(p.density)||
       p.wet<0||p.dry<0||p.wet>4||p.dry>4||p.room < -10000||p.room>0||
       p.early < -10000||p.early>2000||p.late < -10000||p.late>2000)return 0;
    if(!fx->room)fx->room=calloc(1,sizeof(*fx->room));
    FxReverb *r=fx->room;if(!r)return 0;
    r->dry=p.dry;
    r->early=p.wet*fx_level(p.room+p.early);
    r->late=p.wet*fx_level(p.room+p.late);
    r->earlyAt=(unsigned)fx_clamp(p.earlyDelay*rate,0.f,32767.f);
    r->lateAt=(unsigned)fx_clamp(r->earlyAt+p.lateDelay*rate,0.f,32767.f);
    float d=fx_clamp(p.decay,.1f,20.f);
    /* Apply roomHF to the incoming send once. Multiplying it into the
       feedback on every circuit used to suppress the late high end. */
    float ref=isfinite(p.hfRef)&&p.hfRef>0?fx_clamp(p.hfRef,100.f,.45f*rate):fminf(5000.f,.45f*rate);
    r->room_hf=fx_level(p.roomHF>0?0:p.roomHF);
    r->room_pole=expf(-6.283185307f*ref/rate);
    float ratio=fx_clamp(p.ratio,.1f,1.f);
    float high=powf(.001f,.029f*(1.f/ratio-1.f)/d);
    r->damping=fx_clamp((1.f-high)/(1.f+high),0.f,.95f);
    r->spread=fx_clamp(p.diffusion*.01f,0.f,1.f);
    float density=fx_clamp(p.density*.01f,0.f,1.f);
    r->early_mix=r->spread*density;
    r->ap_gain=.57f*r->early_mix;
    const float er_ms[4]={1.73f,3.17f,5.09f,7.97f};
    for(unsigned j=0;j<4;j++)r->er[j]=(unsigned)fx_clamp(
        r->earlyAt+er_ms[j]*.001f*rate,0.f,32767.f);
    for(unsigned j=0;j<2;j++){
        r->ap_len[j]=((unsigned)((j?.00503f:.00331f)*rate))|1u;
        if(r->ap_idx[j]>=r->ap_len[j])r->ap_idx[j]=0;
    }
    static const float seconds[]={.0211f,.0253f,.0317f,.0379f};
    for(unsigned j=0;j<4;j++){
        float len=seconds[j]*rate*(.6f+.004f*fx_clamp(p.density,0,100));
        r->len[j]=(unsigned)fx_clamp(len,1.f,4095.f)|1u;
        if(r->pos[j]>=r->len[j])r->pos[j]=0;
        r->feedback[j]=powf(.001f,(float)r->len[j]/(rate*d));
    }
    return 1;
}
static void fx_bus(VoiceFx *fx,float *buf,unsigned frames,unsigned ch){
    if(fx->gainSet){
        for(unsigned i=0;i<frames;i++)for(unsigned c=0;c<ch;c++)
            buf[i*ch+c]*=fx->channel[c];
    }
    FxReverb *r=fx->room;
    if(!r)return;
    int lfe=ch>=6;
    float norm=1.f/(ch-lfe);
    for(unsigned i=0;i<frames;i++){
        float *row=buf+i*ch,mono=0.f;
        for(unsigned c=0;c<ch;c++)if(!lfe||c!=3)mono+=row[c];
        mono=isfinite(mono)?mono*norm:0.f;
        r->room_low=mono+(r->room_low-mono)*r->room_pole;
        r->data[r->head]=r->room_low+(mono-r->room_low)*r->room_hf;
        float e0=r->data[(r->head-r->earlyAt)&32767u];
        float e1=r->data[(r->head-r->er[0])&32767u];
        float e2=r->data[(r->head-r->er[1])&32767u];
        float e3=r->data[(r->head-r->er[2])&32767u];
        float e4=r->data[(r->head-r->er[3])&32767u];
        float early=r->early*(e0+r->early_mix*(-.18f*e0+.27f*e1+.12f*e2-.15f*e3-.06f*e4));
        float side=r->early*r->early_mix*(.16f*(e1-e2)+.12f*(e3-e4));
        float feed=r->data[(r->head-r->lateAt)&32767u];
        r->head=(r->head+1)&32767u;
        if(r->ap_gain>0.f)for(unsigned j=0;j<2;j++){
            float *cell=&r->ap[j][r->ap_idx[j]];
            float delayed=*cell-r->ap_gain*feed;
            *cell=feed+r->ap_gain*delayed;
            feed=delayed;
            if(++r->ap_idx[j]>=r->ap_len[j])r->ap_idx[j]=0;
        }
        float tap[4],mean=0.f;
        for(unsigned j=0;j<4;j++){
            float x=r->lines[j][r->pos[j]];
            r->low[j]=x+(r->low[j]-x)*r->damping;
            tap[j]=r->low[j];mean+=.25f*tap[j];
        }
        for(unsigned j=0;j<4;j++){
            float scattered=tap[j]-2.f*r->spread*mean;
            float x=feed+r->feedback[j]*scattered;
            r->lines[j][r->pos[j]]=fx_clamp(x,-8.f,8.f);
            if(++r->pos[j]>=r->len[j])r->pos[j]=0;
        }
        /* Mirrored side terms cancel on a mono fold-down. Keep center
           and LFE independent of stereo width. */
        side+=r->late*r->early_mix*.12f*(tap[0]+tap[3]-tap[1]-tap[2]);
        for(unsigned c=0;c<ch;c++){
            float delta=c==0?side:c==1?-side:0.f;
            float wet=(lfe&&c==3)?0.f:early+delta+r->late*(mean+.35f*tap[c&3]);
            row[c]=row[c]*r->dry+wet;
        }
    }
}
