#ifndef SOP_DIRECT_LAYER_H
#define SOP_DIRECT_LAYER_H
#include <android/hardware_buffer_jni.h>

// Same lifetime as the existing single presentation thread. The reference
// belongs to the parent process and is destroyed after pthread_join.
typedef struct {
    JavaVM *vm;
    jobject layer;
    JNIEnv *jni;
    jmethodID present, clear, close;
    int attached, active, warm, disabled;
    unsigned long long direct_frames, egl_frames;
} SopDirect;
static SopDirect layer_ctx;

static int layer_error(JNIEnv *e) {
    if (!(*e)->ExceptionCheck(e)) return 0;
    (*e)->ExceptionDescribe(e);
    (*e)->ExceptionClear(e);
    LOGE("SOP direct: Java bridge unavailable");
    return 1;
}
static void layer_setup(JNIEnv *e, jobject obj) {
    SopDirect *c=&layer_ctx;
    *c=(SopDirect){0};
    if (!obj || (*e)->GetJavaVM(e,&c->vm)!=JNI_OK) return;
    jclass owner=(*e)->GetObjectClass(e,obj);
    if(layer_error(e) || !owner)return;
    c->present=(*e)->GetMethodID(e,owner,"present","(Landroid/hardware/HardwareBuffer;IIIJ)I");
    if(layer_error(e) || !c->present)return;
    c->clear=(*e)->GetMethodID(e,owner,"clear","()V");
    if(layer_error(e) || !c->clear)return;
    jclass ahb=(*e)->FindClass(e,"android/hardware/HardwareBuffer");
    if(layer_error(e) || !ahb)return;
    c->close=(*e)->GetMethodID(e,ahb,"close","()V");
    if(layer_error(e) || !c->close)return;
    c->layer=(*e)->NewGlobalRef(e,obj);
    layer_error(e);
}
static void layer_destroy(JNIEnv *e) {
    if(layer_ctx.layer)(*e)->DeleteGlobalRef(e,layer_ctx.layer);
    layer_ctx=(SopDirect){0};
}
static void layer_attach(void) {
    SopDirect *c=&layer_ctx;
    if(c->layer && (*c->vm)->AttachCurrentThread(c->vm,&c->jni,NULL)==JNI_OK)
        c->attached=1;
}
static void layer_reset(void) {
    SopDirect *c=&layer_ctx;
    if(c->active && c->attached){
        JNIEnv *e=c->jni;
        (*e)->CallVoidMethod(e,c->layer,c->clear);
        if(layer_error(e))c->disabled=1;
    }
    c->active=0;
    c->warm=0;
}
static void layer_detach(void) {
    layer_reset();
    if(layer_ctx.attached)(*layer_ctx.vm)->DetachCurrentThread(layer_ctx.vm);
    LOGI("SOP presentation: direct=%llu egl=%llu",layer_ctx.direct_frames,layer_ctx.egl_frames);
}
static int layer_show(const bb_present_msg *m, AHardwareBuffer *buffer, int sock) {
    SopDirect *c=&layer_ctx;
    JNIEnv *e=c->jni;
    int copy=fcntl(sock,F_DUPFD_CLOEXEC,0);
    if(copy<0)return 0;
    jobject b=AHardwareBuffer_toHardwareBuffer(e,buffer);
    if(layer_error(e) || !b){close(copy);c->disabled=1;return 0;}
    jint result=(*e)->CallIntMethod(e,c->layer,c->present,b,(jint)copy,
                       (jint)m->generation,(jint)m->index,(jlong)m->frame);
    // Unknown ownership after a JNI exception. Never guess a buffer is free.
    if(layer_error(e)){shutdown(sock,SHUT_RDWR);result=-1;}
    (*e)->CallVoidMethod(e,b,c->close);
    if(layer_error(e))c->disabled=1;
    (*e)->DeleteLocalRef(e,b);
    if(result==0)close(copy);
    if(result>0){
        if(!c->active)LOGI("SOP direct: active %ux%u",m->width,m->height);
        c->active=1;
        ++c->direct_frames;
    }
    return result;
}

JNIEXPORT void JNICALL Java_com_sop_recomp_FrameLayer_releaseSlot(
        JNIEnv *env,jclass cls,jint socket_fd,jint generation,jint index,jlong frame,jboolean safe) {
    (void)env;(void)cls;
    if(socket_fd<0)return;
    bb_present_msg rel={BB_PRESENT_MAGIC,BB_PRESENT_VERSION,BB_PRESENT_RELEASE,
                        (uint32_t)generation,{(uint32_t)index},0,0,0,0,(uint64_t)frame};
    // This socket stays tied to its original session even after the app restarts.
    if(!safe || send_msg(socket_fd,&rel)){
        if(!safe)LOGE("SOP direct: release fence failed, stopping instead of reusing image");
        shutdown(socket_fd,SHUT_RDWR);
    }
    close(socket_fd);
}
#endif
