#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
static inline int expanded_mix(void) {
    static atomic_int mode;
    int m=atomic_load_explicit(&mode,memory_order_relaxed);
    if(!m){const char *p=getenv("SOP_STEREO");m=p&&p[0]=='1'?2:1;atomic_store_explicit(&mode,m,memory_order_relaxed);}
    return m==2;
}
// Input after the port's channel remap: FL FR C LFE BL BR SL SR.
// Quad sources have only FL FR BL BR. A 5-channel stream has no LFE.
static inline void mix_stereo(const float *v,unsigned channels,float *l,float *r) {
    float a=v[0],b=v[1];
    if(channels==4){a+=.5f*v[2];b+=.5f*v[3];}
    else if(channels>=3){
        float shared=.70710678f*v[2];
        if(channels>=6)shared+=.25f*v[3];
        a+=shared;b+=shared;
        if(channels==5){a+=.5f*v[3];b+=.5f*v[4];}
        if(channels>=6){a+=.5f*v[4];b+=.5f*v[5];}
        if(channels==7){a+=.35f*v[6];b+=.35f*v[6];}
        if(channels==8){a+=.5f*v[6];b+=.5f*v[7];}
    }
    *l=isfinite(a)?a:0.f;*r=isfinite(b)?b:0.f;
}
static inline void stereo_port(const float *v,float *l,float *r){
    mix_stereo(v,8,l,r);
    const float headroom=1.f/2.70710678f;
    float peak=fmaxf(fabsf(*l),fabsf(*r))*headroom;
    float gain=headroom;
    if(peak>29490.f){
        float excess=peak-29490.f;
        gain*= (29490.f+3276.f*excess/(3276.f+excess))/peak;
    }
    *l*=gain;*r*=gain;
}
static inline void mix_bus(const float *in,unsigned sc,float *out,unsigned dc,float vol){
    float a,b;mix_stereo(in,sc,&a,&b);
    if(dc==1)out[0]+=.5f*(a+b)*vol;
    else{out[0]+=a*vol;out[1]+=b*vol;}
}
