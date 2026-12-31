// Emulator-only JNI lifecycle fixture. Never linked into the arm64 application.
#include <jni.h>
#include <android/log.h>
#include <stdio.h>
#define API(n) Java_com_sop_recomp_GameActivity_##n
static int running;
JNIEXPORT jboolean JNICALL API(nativeStartGame)(JNIEnv *env,jobject obj,jstring n,jstring f,jstring e,jboolean pt,jboolean mix,jboolean fx,jboolean burst,jboolean quiet,jboolean shadows,jint quality43,jint target,jboolean warm,jobject layer){
    char buf[512];int w=0,h=0;
    const char *path=(*env)->GetStringUTFChars(env,f,NULL);
    snprintf(buf,sizeof buf,"%s/res.cfg",path);FILE *r=fopen(buf,"r");
    if(r){fscanf(r,"%d%d",&w,&h);fclose(r);}
    (*env)->ReleaseStringUTFChars(env,f,path);
    __android_log_print(ANDROID_LOG_INFO,"SopTest","start %dx%d pt=%d mix=%d previous=%d limit=%d",w,h,pt,mix,running,target);
    running=1;return 1;
}
JNIEXPORT void JNICALL API(nativeStopGame)(JNIEnv *e,jobject o){running=0;__android_log_print(ANDROID_LOG_INFO,"SopTest","stop");}
JNIEXPORT void JNICALL API(nativeUpdatePad)(JNIEnv *e,jobject o,jstring v){}
JNIEXPORT void JNICALL API(nativeSetSurface)(JNIEnv *e,jobject o,jobject s,jint w,jint h){}
JNIEXPORT jboolean JNICALL API(nativeGameExited)(JNIEnv *e,jobject o){return 0;}
JNIEXPORT jfloat JNICALL API(nativeGetFps)(JNIEnv *e,jobject o){return 0;}
JNIEXPORT jlong JNICALL API(nativeGetFrames)(JNIEnv *e,jobject o){return 0;}
JNIEXPORT jint JNICALL API(nativeRate)(JNIEnv *e,jobject o,jint t,jboolean warm){return t==25&&warm?20:t;}
