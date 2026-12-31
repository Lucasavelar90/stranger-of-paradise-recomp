#ifndef SOP_SESSION_CLOCK_H
#define SOP_SESSION_CLOCK_H
#include <android/sharedmem.h>
#include <sys/mman.h>
#include "frame_policy.h"

static SopPolicy *session_policy;
static int session_create(int mode,int warm){
    int fd=ASharedMemory_create("SopClock",sizeof(SopPolicy));
    if(fd<0)return -1;
    void *b=mmap(NULL,sizeof(SopPolicy),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(b==MAP_FAILED){close(fd);return -1;}
    session_policy=b;
    session_policy->magic=SOP_POLICY_MAGIC;
    atomic_init(&session_policy->mode,mode);
    atomic_init(&session_policy->warm,warm);
    atomic_init(&session_policy->last_target,-2);
    atomic_init(&session_policy->film_until,0);
    atomic_init(&session_policy->submitted,0);
    atomic_init(&session_policy->decoded,0);
    return fd;
}
static void session_child(int fd){
    // The fixed VideoOut setting is read once. It cannot follow movies.
    unsetenv("BB_FPS_LIMIT");
    unsetenv("SOP_CLOCK_FD");
    if(fd>=3 && !fcntl(fd,F_SETFD,0)) {
        char value[32]; snprintf(value,sizeof value,"%d",fd);
        setenv("SOP_CLOCK_FD",value,1);
    }
}
static void session_clear(void){
    if(session_policy)munmap(session_policy,sizeof *session_policy);
    session_policy=NULL;
}
static void session_present(SopClock *c){
    // If the producer did not register, fail open. Never hold back a video.
    int rate=session_policy && atomic_load(&session_policy->submitted)?
        sop_target(session_policy,sop_now_ns()):0;
    sop_tick(c,rate,1);
}
JNIEXPORT jint JNICALL Java_com_sop_recomp_GameActivity_nativeRate(
        JNIEnv *env,jobject self,jint mode,jboolean warm) {
    (void)env;(void)self;
    // UI thread only. No access from callbacks after nativeStopGame.
    if(!session_policy)return 0;
    atomic_store(&session_policy->warm,(int)warm);
    atomic_store(&session_policy->mode,(int)mode);
    if(!atomic_load(&session_policy->submitted))return 0;
    return sop_target(session_policy,sop_now_ns());
}
#endif
