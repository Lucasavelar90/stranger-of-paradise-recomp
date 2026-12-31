#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <aaudio/AAudio.h>
#include <stdatomic.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "SopPlayer", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "SopPlayer", __VA_ARGS__)

#define BB_PRESENT_MAGIC 0x52504242u
#define BB_PRESENT_VERSION 3u
#define BB_PRESENT_MAX_BUFFERS 8u
enum {
    BB_PRESENT_HELLO = 1,
    BB_PRESENT_BUFFER = 2,
    BB_PRESENT_FRAME = 3,
    BB_PRESENT_RELEASE = 4,
    BB_PRESENT_RESET = 5,
    BB_PRESENT_BYE = 6,
    BB_PRESENT_MODE = 7,
};
typedef struct {
    uint32_t magic;
    uint16_t version, type;
    uint32_t generation;
    union { uint32_t index, flags; };
    uint32_t width, height, format, count;
    uint64_t frame;
} bb_present_msg;

#ifndef EGL_NATIVE_BUFFER_ANDROID
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#endif
#ifndef EGL_IMAGE_PRESERVED_KHR
#define EGL_IMAGE_PRESERVED_KHR 0x30D2
#endif

typedef EGLClientBuffer (EGLAPIENTRYP PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)(const AHardwareBuffer *buffer);

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow *g_win = NULL;
static int g_win_dirty = 0;
static int g_win_w = 0;
static int g_win_h = 0;
static int g_flip_y = 0;
static atomic_int g_running = 0;
static atomic_int audio_visible = 0;
static pthread_t audio_thread;
static int audio_started;
static int audio_fd = -1;

static AAudioStream *open_audio_output(void) {
    AAudioStreamBuilder *builder = NULL;
    AAudioStream *stream = NULL;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return NULL;
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setSampleRate(builder, 48000);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (result != AAUDIO_OK) return NULL;
    if (AAudioStream_requestStart(stream) != AAUDIO_OK) {
        AAudioStream_close(stream);
        return NULL;
    }
    LOGI("Game audio started at %d Hz", AAudioStream_getSampleRate(stream));
    return stream;
}

// Keep draining the game's stereo FIFO while the surface or audio route is gone.
static void *play_audio(void *unused) {
    (void)unused;
    AAudioStream *stream = NULL;
    struct pollfd source = { .fd = audio_fd, .events = POLLIN };
    int16_t samples[512 * 2];
    size_t carry = 0;
    time_t retry = 0;
    while (g_running) {
        if (!audio_visible && stream) {
            AAudioStream_close(stream);
            stream = NULL;
        }
        if (poll(&source, 1, 100) <= 0) continue;
        ssize_t count = read(audio_fd, (uint8_t *)samples + carry, sizeof(samples) - carry);
        if (count <= 0) continue;
        size_t total = carry + (size_t)count;
        int frames = (int)(total / 4);
        carry = total & 3u;
        if (!audio_visible) { if (carry) memmove(samples, (uint8_t *)samples + frames * 4, carry); continue; }
        if (!stream && time(NULL) >= retry) {
            stream = open_audio_output();
            retry = time(NULL) + 1;
        }
        for (int offset = 0; stream && offset < frames && g_running;) {
            int written = AAudioStream_write(stream, samples + offset * 2,
                                             frames - offset, 50000000);
            if (written < 0) {
                LOGE("Game audio write failed: %s", AAudio_convertResultToText(written));
                AAudioStream_close(stream);
                stream = NULL;
                break;
            }
            if (!written) break;
            offset += written;
        }
        if (carry) memmove(samples, (uint8_t *)samples + frames * 4, carry);
    }
    if (stream) AAudioStream_close(stream);
    return NULL;
}
static pid_t g_child_pid = -1;
static pthread_t g_thread;
static int g_sock_fd = -1;
static _Atomic float g_fps = 0.0f;
static _Atomic uint64_t g_frames = 0;
static char g_pad_path[512];
static char g_pad_tmp[520];
static char g_native_dir[512];
static char g_files_dir[512];
static char g_ext_dir[512];

static int send_msg(int sock, const bb_present_msg *m) {
    struct iovec iov = {(void *)m, sizeof *m};
    struct msghdr mh = {0};
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    return sendmsg(sock, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof *m ? 0 : -1;
}

static int recv_msg(int sock, bb_present_msg *m, int *fd) {
    struct iovec iov = {m, sizeof *m};
    char ctrl[CMSG_SPACE(sizeof(int) * 4)] = {0};
    struct msghdr mh = {0};
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = ctrl;
    mh.msg_controllen = sizeof ctrl;
    *fd = -1;
    ssize_t n;
    do { n = recvmsg(sock, &mh, MSG_CMSG_CLOEXEC); } while (n < 0 && errno == EINTR);
    for (struct cmsghdr *c = (n >= 0 && mh.msg_controllen) ? CMSG_FIRSTHDR(&mh) : NULL;
         c; c = CMSG_NXTHDR(&mh, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            size_t cnt = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < cnt; ++i) {
                int g;
                memcpy(&g, CMSG_DATA(c) + i * sizeof(int), sizeof g);
                if (*fd < 0) *fd = g;
                else close(g);
            }
        }
    }
    return (n == (ssize_t)sizeof *m && m->magic == BB_PRESENT_MAGIC) ? 0 : -1;
}

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[512];
        glGetShaderInfoLog(s, sizeof buf, NULL, buf);
        LOGE("Shader compile failed: %s", buf);
    }
    return s;
}

static atomic_int presentation_ended;
static int presentation_started;
#include "session_clock.h"
#include "direct_layer.h"
static void *present_loop(void *arg) {
    (void)arg;
    SopClock frame_clock={0};
    int eligible[BB_PRESENT_MAX_BUFFERS]={0};
    unsigned pool_size=0, idle_polls=0;
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL)) {
        LOGE("eglInitialize failed");
        return NULL;
    }

    const EGLint cfg_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint num_cfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &num_cfg) || num_cfg < 1) {
        LOGE("eglChooseConfig failed");
        eglTerminate(dpy);
        return NULL;
    }

    const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    const EGLint pbuf_attrs[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLSurface pbuf = eglCreatePbufferSurface(dpy, cfg, pbuf_attrs);
    if (ctx == EGL_NO_CONTEXT || pbuf == EGL_NO_SURFACE || !eglMakeCurrent(dpy, pbuf, pbuf, ctx)) {
        LOGE("EGL context setup failed");
        return NULL;
    }

    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC pGetNativeClientBuffer =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFNEGLCREATEIMAGEKHRPROC pCreateImageKHR =
        (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC pDestroyImageKHR =
        (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC pImageTargetTex =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");

    if (!pGetNativeClientBuffer || !pCreateImageKHR || !pDestroyImageKHR || !pImageTargetTex) {
        LOGE("Missing required EGL_ANDROID_get_native_client_buffer / KHR_image extensions");
        return NULL;
    }

    const char *vs_src =
        "attribute vec2 aPos;\n"
        "attribute vec2 aUv;\n"
        "varying vec2 vUv;\n"
        "void main() {\n"
        "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "  vUv = aUv;\n"
        "}\n";
    const char *fs_src =
        "#extension GL_OES_EGL_image_external : require\n"
        "precision mediump float;\n"
        "varying vec2 vUv;\n"
        "uniform samplerExternalOES uTex;\n"
        "void main() {\n"
        "  gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0);\n"
        "}\n";

    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "uTex"), 0);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    EGLSurface win_surf = EGL_NO_SURFACE;
    ANativeWindow *cur_win = NULL;
    AHardwareBuffer *bufs[BB_PRESENT_MAX_BUFFERS] = {0};
    EGLImageKHR egl_imgs[BB_PRESENT_MAX_BUFFERS] = {0};
    uint32_t cur_gen = 0;
    uint32_t frame_w = 1280, frame_h = 720;

    struct timespec t_last;
    clock_gettime(CLOCK_MONOTONIC, &t_last);
    uint64_t fps_frames = 0;

    while (g_running) {
        struct pollfd sp = {g_sock_fd, POLLIN, 0};
        int pr = poll(&sp, 1, 50);
        if (pr <= 0) {
            if (pr < 0 && errno != EINTR) break;
            pthread_mutex_lock(&g_lock);
            int drop = (g_win_dirty && !g_win && cur_win);
            if (drop) g_win_dirty = 0;
            pthread_mutex_unlock(&g_lock);
            // A stalled compositor must not hold all presentation slots.
            if(layer_ctx.active && (++idle_polls>=20 || drop)){
                if(!drop)layer_ctx.disabled=1;
                layer_reset();
            }
            if (drop) {
                eglMakeCurrent(dpy, pbuf, pbuf, ctx);
                if (win_surf != EGL_NO_SURFACE) { eglDestroySurface(dpy, win_surf); win_surf = EGL_NO_SURFACE; }
                ANativeWindow_release(cur_win);
                cur_win = NULL;
            }
            continue;
        }
        bb_present_msg m;
        int fd = -1;
        if (recv_msg(g_sock_fd, &m, &fd) != 0) {
            if (fd >= 0) close(fd);
            LOGI("present socket closed");
            break;
        }

        idle_polls=0;
        if (m.type == BB_PRESENT_HELLO) {
            pool_size=m.count;
            cur_gen = m.generation;
            if (m.width > 0 && m.height > 0) { frame_w = m.width; frame_h = m.height; }
            bb_present_msg ans = {BB_PRESENT_MAGIC, BB_PRESENT_VERSION, BB_PRESENT_HELLO,
                                  m.generation, {0}, m.width, m.height, m.format, m.count, 0};
            send_msg(g_sock_fd, &ans);
        } else if (m.type == BB_PRESENT_RESET) {
            frame_clock=(SopClock){0};
            layer_reset();
            pool_size=m.count;
            memset(eligible,0,sizeof eligible);
            for (uint32_t i = 0; i < BB_PRESENT_MAX_BUFFERS; ++i) {
                if (egl_imgs[i] != EGL_NO_IMAGE_KHR && egl_imgs[i]) {
                    pDestroyImageKHR(dpy, egl_imgs[i]);
                    egl_imgs[i] = EGL_NO_IMAGE_KHR;
                }
                if (bufs[i]) { AHardwareBuffer_release(bufs[i]); bufs[i] = NULL; }
            }
            cur_gen = m.generation;
        } else if (m.type == BB_PRESENT_BUFFER) {
            AHardwareBuffer *b = NULL;
            if (AHardwareBuffer_recvHandleFromUnixSocket(g_sock_fd, &b) == 0 && b && m.index < BB_PRESENT_MAX_BUFFERS) {
                AHardwareBuffer_Desc d;
                AHardwareBuffer_describe(b, &d);
                eligible[m.index]=d.width==1280 && d.height==720 && d.layers==1 &&
                    d.format==AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM &&
                    (d.usage & AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE) &&
                    (d.usage & 0x800ULL); // overlay usage in the S25 allocation
                if (d.width > 0 && d.height > 0) { frame_w = d.width; frame_h = d.height; }
                if (egl_imgs[m.index] != EGL_NO_IMAGE_KHR && egl_imgs[m.index]) {
                    pDestroyImageKHR(dpy, egl_imgs[m.index]);
                    egl_imgs[m.index] = EGL_NO_IMAGE_KHR;
                }
                if (bufs[m.index]) AHardwareBuffer_release(bufs[m.index]);
                bufs[m.index] = b;
                EGLClientBuffer cbuf = pGetNativeClientBuffer(b);
                const EGLint iattrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
                egl_imgs[m.index] = pCreateImageKHR(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, cbuf, iattrs);
                if (!egl_imgs[m.index] || egl_imgs[m.index] == EGL_NO_IMAGE_KHR) {
                    LOGE("eglCreateImageKHR failed for slot %u (%ux%u fmt=%u)", m.index, d.width, d.height, d.format);
                }
            }
        } else if (m.type == BB_PRESENT_FRAME) {
            if (fd >= 0) {
                struct pollfd fp = {fd, POLLIN, 0};
                int ready;
                int attempts = 50;
                do {
                    ready = poll(&fp, 1, 100);
                } while (g_running && --attempts && (ready == 0 || (ready < 0 && errno == EINTR)));
                close(fd);
                fd = -1;
                if (!g_running) break;
                if (ready < 0 || !(fp.revents & POLLIN) || (fp.revents & POLLERR)) {
                    LOGE("Invalid frame fence, events=%x", fp.revents);
                    shutdown(g_sock_fd, SHUT_RDWR);
                    break;
                }
            }

            pthread_mutex_lock(&g_lock);
            int dirty = g_win_dirty;
            ANativeWindow *want_win = g_win;
            // The UI can release g_win as soon as we unlock.
            if (want_win && (dirty || want_win != cur_win)) ANativeWindow_acquire(want_win);
            int win_w = g_win_w, win_h = g_win_h;
            int flip_y = g_flip_y;
            g_win_dirty = 0;
            pthread_mutex_unlock(&g_lock);

            if (dirty || want_win != cur_win) {
                frame_clock=(SopClock){0};
                layer_reset();
                eglMakeCurrent(dpy, pbuf, pbuf, ctx);
                if (win_surf != EGL_NO_SURFACE) {
                    eglDestroySurface(dpy, win_surf);
                    win_surf = EGL_NO_SURFACE;
                }
                if (cur_win) { ANativeWindow_release(cur_win); cur_win = NULL; }
                if (want_win) {
                    cur_win = want_win;
                    win_surf = eglCreateWindowSurface(dpy, cfg, cur_win, NULL);
                    if (win_surf != EGL_NO_SURFACE && eglMakeCurrent(dpy, win_surf, win_surf, ctx)) {
                        eglSwapInterval(dpy, 0);
                    } else {
                        LOGE("Window surface initialization failed: 0x%x", eglGetError());
                        if (win_surf != EGL_NO_SURFACE) eglDestroySurface(dpy, win_surf);
                        win_surf = EGL_NO_SURFACE;
                        ANativeWindow_release(cur_win);
                        cur_win = NULL;
                    }
                }
            }

            int handed=0, paced=0;
            if (win_surf != EGL_NO_SURFACE && m.generation == cur_gen &&
                m.index<BB_PRESENT_MAX_BUFFERS && eligible[m.index] && bufs[m.index] &&
                layer_ctx.warm && layer_ctx.attached && !layer_ctx.disabled &&
                !flip_y && pool_size>=3 && win_w==1280 && win_h==720 && g_running){
                session_present(&frame_clock);
                paced=1;
                handed=layer_show(&m,bufs[m.index],g_sock_fd);
                if(handed<0)break;
            }
            if(!handed && layer_ctx.active)layer_reset();
            if (!handed && win_surf != EGL_NO_SURFACE && m.generation == cur_gen &&
                m.index < BB_PRESENT_MAX_BUFFERS && egl_imgs[m.index] && egl_imgs[m.index] != EGL_NO_IMAGE_KHR) {
                if (win_w <= 0 || win_h <= 0) {
                    eglQuerySurface(dpy, win_surf, EGL_WIDTH, &win_w);
                    eglQuerySurface(dpy, win_surf, EGL_HEIGHT, &win_h);
                }
                glViewport(0, 0, win_w, win_h);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);

                // Fit 16:9 game frame centered inside device screen
                float src_ar = (float)frame_w / (float)(frame_h ? frame_h : 1);
                float dst_ar = (float)win_w / (float)(win_h ? win_h : 1);
                float sx = 1.0f, sy = 1.0f;
                if (dst_ar > src_ar) sx = src_ar / dst_ar;
                else sy = dst_ar / src_ar;

                float v_top = flip_y ? 1.0f : 0.0f;
                float v_bot = flip_y ? 0.0f : 1.0f;
                const GLfloat pos[] = { -sx, -sy,  sx, -sy,  -sx, sy,  sx, sy };
                const GLfloat uvs[] = { 0.0f, v_bot, 1.0f, v_bot, 0.0f, v_top, 1.0f, v_top };

                glUseProgram(prog);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
                pImageTargetTex(GL_TEXTURE_EXTERNAL_OES, egl_imgs[m.index]);
                glEnableVertexAttribArray(0);
                glEnableVertexAttribArray(1);
                glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uvs);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                // RELEASE has no return fence. Finish reading the shared image
                // before Vulkan can reuse its slot.
                glFinish();
                if(!paced && g_running)session_present(&frame_clock);
                layer_ctx.egl_frames++;
                if (eglSwapBuffers(dpy, win_surf)) {
                    layer_ctx.warm=1;
                } else {
                    LOGE("Window swap failed: 0x%x", eglGetError());
                    eglMakeCurrent(dpy, pbuf, pbuf, ctx);
                    eglDestroySurface(dpy, win_surf);
                    win_surf = EGL_NO_SURFACE;
                    ANativeWindow_release(cur_win);
                    cur_win = NULL;
                }
            }

            bb_present_msg rel = {BB_PRESENT_MAGIC, BB_PRESENT_VERSION, BB_PRESENT_RELEASE,
                                  m.generation, {m.index}, 0, 0, 0, 0, m.frame};
            if(!handed)send_msg(g_sock_fd, &rel);

            g_frames++;
            fps_frames++;
            struct timespec t_now;
            clock_gettime(CLOCK_MONOTONIC, &t_now);
            double dt = (t_now.tv_sec - t_last.tv_sec) + (t_now.tv_nsec - t_last.tv_nsec) * 1e-9;
            if (dt >= 0.5) {
                g_fps = (float)(fps_frames / dt);
                fps_frames = 0;
                t_last = t_now;
            }
        } else if (m.type == BB_PRESENT_BYE) {
            if (fd >= 0) close(fd);
            break;
        }
        if (fd >= 0) close(fd);
    }

    eglMakeCurrent(dpy, pbuf, pbuf, ctx);
    for (uint32_t i = 0; i < BB_PRESENT_MAX_BUFFERS; ++i) {
        if (egl_imgs[i] && egl_imgs[i] != EGL_NO_IMAGE_KHR) pDestroyImageKHR(dpy, egl_imgs[i]);
        if (bufs[i]) AHardwareBuffer_release(bufs[i]);
    }
    if (win_surf != EGL_NO_SURFACE) eglDestroySurface(dpy, win_surf);
    if (cur_win) ANativeWindow_release(cur_win);
    glDeleteTextures(1, &tex);
    glDeleteProgram(prog);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(dpy, pbuf);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    return NULL;
}

static void *present_thread(void *arg) {
    layer_attach();
    present_loop(arg);
    layer_detach();
    presentation_ended = 1;
    return NULL;
}

JNIEXPORT void JNICALL Java_com_sop_recomp_GameActivity_nativeSetSurface(
    JNIEnv *env, jobject thiz, jobject surface, jint w, jint h) {
    (void)thiz;
    ANativeWindow *nw = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    audio_visible = nw != NULL;
    pthread_mutex_lock(&g_lock);
    if (g_win) ANativeWindow_release(g_win);
    g_win = nw;
    g_win_w = w;
    g_win_h = h;
    g_win_dirty = 1;
    pthread_mutex_unlock(&g_lock);
}

JNIEXPORT jboolean JNICALL Java_com_sop_recomp_GameActivity_nativeStartGame(
    JNIEnv *env, jobject thiz, jstring jNativeDir, jstring jFilesDir, jstring jExtDir, jboolean pt, jboolean mix, jboolean effects, jboolean burst, jboolean quiet, jboolean shadows, jint quality43, jint target, jboolean warm, jobject layer) {
    (void)thiz;
    if (g_running) return JNI_TRUE;

    const char *nd = (*env)->GetStringUTFChars(env, jNativeDir, NULL);
    const char *fd = (*env)->GetStringUTFChars(env, jFilesDir, NULL);
    const char *ed = (*env)->GetStringUTFChars(env, jExtDir, NULL);
    snprintf(g_native_dir, sizeof g_native_dir, "%s", nd);
    snprintf(g_files_dir, sizeof g_files_dir, "%s", fd);
    snprintf(g_ext_dir, sizeof g_ext_dir, "%s", ed);
    (*env)->ReleaseStringUTFChars(env, jNativeDir, nd);
    (*env)->ReleaseStringUTFChars(env, jFilesDir, fd);
    (*env)->ReleaseStringUTFChars(env, jExtDir, ed);

    snprintf(g_pad_path, sizeof g_pad_path, "%s/pad.txt", g_files_dir);
    snprintf(g_pad_tmp, sizeof g_pad_tmp, "%s/pad.txt.tmp", g_files_dir);
    {
        FILE *pf = fopen(g_pad_path, "w");
        if (pf) fclose(pf);
    }

    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv) != 0) {
        LOGE("socketpair failed: %s", strerror(errno));
        return JNI_FALSE;
    }

    char audio_path[600];
    snprintf(audio_path, sizeof audio_path, "%s/game-audio.fifo", g_files_dir);
    struct stat info;
    if (mkfifo(audio_path, 0600) == 0 ||
        (errno == EEXIST && lstat(audio_path, &info) == 0 && S_ISFIFO(info.st_mode))) {
        audio_fd = open(audio_path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    }
    audio_started = 0;
    g_running = 1;
    if (audio_fd >= 0) {
        audio_started = pthread_create(&audio_thread, NULL, play_audio, NULL) == 0;
    }
    int policy_fd=session_create(target,warm);
    pid_t owner = getpid();
    pid_t pid = fork();
    if (pid < 0) {
        LOGE("fork failed: %s", strerror(errno));
        g_running = 0;
        if (audio_started) pthread_join(audio_thread, NULL);
        if (audio_fd >= 0) close(audio_fd);
        audio_fd = -1;
        if(policy_fd>=0)close(policy_fd);
        session_clear();
        close(sv[0]); close(sv[1]);
        return JNI_FALSE;
    }
    if (pid == 0) {
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner) _exit(126);
        close(sv[0]);
        session_child(policy_fd);
        char logdir[512], logpath[560];
        snprintf(logdir, sizeof logdir, "%s/logs", g_files_dir);
        mkdir(logdir, 0755);
        snprintf(logpath, sizeof logpath, "%s/app.log", logdir);
        int lfd = open(logpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (lfd >= 0) {
            dup2(lfd, STDOUT_FILENO);
            dup2(lfd, STDERR_FILENO);
            close(lfd);
        }

        char ld_preload[1280], vk_drv[600], aot_path[600], supp[2400], miss_log[600];
        char setpc_inline[600], user_dir[600], fd_str[16];
        char boot_bin[600], app0_dir[600], content_bin[600], exe_path[600];

        if(burst)
            snprintf(ld_preload, sizeof ld_preload, "%s/libcap_hook_apk.so:%s/libburst_cache.so", g_native_dir, g_native_dir);
        else
            snprintf(ld_preload, sizeof ld_preload, "%s/libcap_hook_apk.so", g_native_dir);
        snprintf(vk_drv, sizeof vk_drv, "%s/libturnip_stablev2.so", g_native_dir);
        snprintf(aot_path, sizeof aot_path, "%s/libbbaot.so", g_files_dir);
        snprintf(supp, sizeof supp, "%s/libbbaot-sopfix.so:%s/libbbaot-sopfix2.so:%s/libbbaot-sopfix3.so:%s/libbbaot-sopfix4.so",
                 g_native_dir, g_native_dir, g_native_dir, g_native_dir);
        snprintf(miss_log, sizeof miss_log, "%s/aot-misses.log", logdir);
        snprintf(setpc_inline, sizeof setpc_inline, "%s/setpc-inline.bin", g_files_dir);
        snprintf(user_dir, sizeof user_dir, "%s/user", g_files_dir);
        snprintf(fd_str, sizeof fd_str, "%d", sv[1]);
        snprintf(boot_bin, sizeof boot_bin, "%s/boot-linked.bin", g_files_dir);
        snprintf(app0_dir, sizeof app0_dir, "%s/app0", g_ext_dir);
        snprintf(content_bin, sizeof content_bin, "%s/content.bin", g_files_dir);
        snprintf(exe_path, sizeof exe_path, "%s/libbb_probe.so", g_native_dir);

        chdir(g_files_dir);
        setenv("LD_LIBRARY_PATH", g_native_dir, 1);
        setenv("LD_PRELOAD", ld_preload, 1);
        setenv("BB_VULKAN_DRIVER", vk_drv, 1);
        setenv("BB_AOT", aot_path, 1);
        setenv("BB_AOT_SUPPLEMENT", supp, 1);
        setenv("BB_AOT_MISS_LOG", miss_log, 1);
        setenv("BB_SETPC_INLINE", setpc_inline, 1);
        setenv("BB_ASYNC_SUBMIT", "0", 1);
        setenv("BB_HONEST_FLIPS", "1", 1);
        setenv("BB_UPSCALER", "off", 1);
        setenv("BB_TEXTURE_QUALITY", "full", 1);
        int rw = 1280, rh = 720;
        char rpath[600], rws[16], rhs[16];
        snprintf(rpath, sizeof rpath, "%s/res.cfg", g_files_dir);
        FILE *rf = fopen(rpath, "r");
        if (rf) { int w=0, h=0; if (fscanf(rf, "%d %d", &w, &h) == 2 && w >= 320 && w <= 3840 && h >= 180 && h <= 2160) { rw = w; rh = h; } fclose(rf); }
        snprintf(rws, sizeof rws, "%d", rw); snprintf(rhs, sizeof rhs, "%d", rh);
        setenv("BB_SCREEN_W", rws, 1);
        setenv("BB_SCREEN_H", rhs, 1);
        setenv("BB_INTERNAL_WIDTH", rws, 1);
        setenv("BB_INTERNAL_HEIGHT", rhs, 1);
        // Preserve the launcher's resolution and the renderer's native path.
        if (rw==1280 && rh==720) {
            setenv("BB_RENDER_RES","1280x720",1);
            setenv("BB_OUTPUT_RES","1280x720",1);
        }
        setenv("BB_FPS", "1", 1);
        setenv("BB_PAD_FILE", g_pad_path, 1);
        setenv("BB_PAD_QUIET", "1", 1);
        setenv("BB_AUDIO", audio_started ? "fifo" : "none", 1);
        if (audio_started) setenv("BB_AUDIO_FIFO", audio_path, 1);
        setenv("HOME", user_dir, 1);
        unsetenv("TU_DEBUG");
        unsetenv("LIGHT_HALF43");
        if(rw==1280 && rh==720 && (quality43==1 || quality43==2)){
            char opt_driver[640];
            snprintf(opt_driver,sizeof opt_driver,"%s/libcastle43.so",g_native_dir);
            if(access(opt_driver,R_OK)==0){
                setenv("REAL_DRIVER",vk_drv,1);
                setenv("TU_DEBUG","sysmem",1);
                if(quality43==1)setenv("LIGHT_HALF43","1",1);
                setenv("BB_VULKAN_DRIVER",opt_driver,1);
            }
        }
        setenv("SOP_SHADOW_BLEND",shadows?"1":"0",1);
        setenv("SOP_SHORT_FX",quiet?"1":"0",1);
        setenv("SOP_HDR_NEIGHBORS","0",1); /* 0.3.3 white-screen regression */
        setenv("SOP_BURST_REBUILD",burst?"1":"0",1);
        setenv("SOP_NGS_FX",effects?"1":"0",1);
        setenv("SOP_STEREO",mix?"1":"0",1);
        if(pt) {
            char dir[640];
            snprintf(dir,sizeof dir,"%s/sop-pt",g_files_dir);
            setenv("SOP_PT_DIR",dir,1);
            setenv("BB_LANGUAGE","3",1);
        } else { unsetenv("SOP_PT_DIR"); unsetenv("BB_LANGUAGE"); }
        fprintf(stderr,"SOP Play: pt=%d stereo=%d\n",(int)pt,(int)mix);
        fflush(stderr);
        setenv("BB_DRIVER_PIPELINE_CACHE", "1", 1);
        setenv("BB_ASYNC_FENCES", "0", 1);
        setenv("BB_FAULT_SKIP_TEXTURES", "0", 1);
        setenv("BB_SUBMIT_AHEAD", "0", 1);
        setenv("BB_ASYNC_PIPELINES", "0", 1);
        setenv("BB_DRAW_PIPE", "0", 1);
        setenv("BB_HOIST_COPIES", "1", 1);
        setenv("BB_UBO", "0", 1);
        setenv("BB_WARMUP_THREADS", "1", 1);
        setenv("BB_GPUCOMM_CPUS", "6,7", 1);
        setenv("BB_TEXTURE_HELPER", "0", 1);
        setenv("BB_PREP_WORKERS", "1", 1);
        setenv("BB_VK_RECORD_THREAD", "0", 1);
        setenv("BB_FAULT_DRAIN", "0", 1);
        setenv("BB_VMA_DEDICATED_MB", "0", 1);
        setenv("BB_VMA_BLOCK_MB", "256", 1);
        setenv("BB_BREADCRUMBS", "0", 1);
        setenv("BB_VBLANK_HZ", "480", 1);
        setenv("BB_GPU_WRITES_IN_PLACE", "1", 1);
        setenv("BB_CONSTANTS_IN_PLACE", "1", 1);
        setenv("BB_GPU_WRITE_TWINS_MAX", "262144", 1);
        setenv("SOP_COLLISION_POOL", "0", 1);
        setenv("SOP_TRY_PREPARED_MIRROR", "1", 1);
        setenv("SOP_UMA_DIRECT_READBACK", "1", 1);
        setenv("SOP_UMA_DIRECT_VERIFY", "0", 1);
        setenv("SOP_VK_CMD_DEDUP", "1", 1);
        setenv("SOP_POST_ARENA_PROF", "0", 1);
        setenv("SOP_PROF_DETAIL", "0", 1);
        setenv("BB_READBACKS", "2", 1);
        setenv("BB_HOT_PAGES_MB", "32", 1);
        setenv("BB_READBACK_QUEUE", "1", 1);
        setenv("BB_PRESENT_FD", fd_str, 1);
        setenv("BB_PRESENT_SOCKET", "/tmp/cap.sock", 1);

        char *const argv[] = {
            exe_path, boot_bin, "--sop", "--app0", app0_dir,
            "--content-profile", content_bin, "--user", user_dir,
            "--timeout", "0", NULL
        };
        execv(exe_path, argv);
        fprintf(stderr, "execv(%s) failed: %s\n", exe_path, strerror(errno));
        _exit(127);
    }

    close(sv[1]);
    if(policy_fd>=0)close(policy_fd);
    layer_setup(env,layer);
    g_child_pid = pid;
    pthread_mutex_lock(&g_lock);
    g_win_dirty = 1;
    g_frames = 0;
    g_fps = 0;
    pthread_mutex_unlock(&g_lock);
    g_sock_fd = sv[0];
    presentation_ended = 0;
    presentation_started = pthread_create(&g_thread, NULL, present_thread, NULL) == 0;
    if (!presentation_started) presentation_ended = 1;
    LOGI("Started child pid=%d", (int)pid);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_com_sop_recomp_GameActivity_nativeUpdatePad(
    JNIEnv *env, jobject thiz, jstring jState) {
    (void)thiz;
    if (!g_pad_path[0]) return;
    const char *s = (*env)->GetStringUTFChars(env, jState, NULL);
    FILE *f = fopen(g_pad_tmp, "w");
    if (f) {
        if (s && *s) fputs(s, f);
        fclose(f);
        rename(g_pad_tmp, g_pad_path);
    }
    (*env)->ReleaseStringUTFChars(env, jState, s);
}

JNIEXPORT void JNICALL Java_com_sop_recomp_GameActivity_nativeSetFlipY(
    JNIEnv *env, jobject thiz, jboolean flip) {
    (void)env; (void)thiz;
    pthread_mutex_lock(&g_lock);
    g_flip_y = flip ? 1 : 0;
    pthread_mutex_unlock(&g_lock);
}

JNIEXPORT jfloat JNICALL Java_com_sop_recomp_GameActivity_nativeGetFps(JNIEnv *env, jobject thiz) {
    (void)env; (void)thiz;
    return g_fps;
}

JNIEXPORT jlong JNICALL Java_com_sop_recomp_GameActivity_nativeGetFrames(JNIEnv *env, jobject thiz) {
    (void)env; (void)thiz;
    return (jlong)g_frames;
}

JNIEXPORT jboolean JNICALL Java_com_sop_recomp_GameActivity_nativeGameExited(JNIEnv *env, jobject thiz) {
    (void)env; (void)thiz;
    if (g_child_pid <= 0 || presentation_ended) return JNI_TRUE;
    int status;
    if (waitpid(g_child_pid, &status, WNOHANG) != g_child_pid) return JNI_FALSE;
    g_child_pid = -1;
    return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_com_sop_recomp_GameActivity_nativeStopGame(JNIEnv *env, jobject thiz) {
    (void)env; (void)thiz;
    if (!g_running) return;
    g_running = 0;
    if (g_child_pid > 0) {
        kill(g_child_pid, SIGTERM);
    }
    if (g_sock_fd >= 0) {
        shutdown(g_sock_fd, SHUT_RDWR);
    }
    if (presentation_started) pthread_join(g_thread, NULL);
    session_clear();
    layer_destroy(env);
    if (g_sock_fd >= 0) {
        close(g_sock_fd);
        g_sock_fd = -1;
    }
    if (audio_started) pthread_join(audio_thread, NULL);
    if (audio_fd >= 0) close(audio_fd);
    audio_fd = -1;
    if (g_child_pid > 0) {
        int st = 0;
        if (waitpid(g_child_pid, &st, WNOHANG) == 0) {
            usleep(100000);
            kill(g_child_pid, SIGKILL);
            waitpid(g_child_pid, &st, 0);
        }
        g_child_pid = -1;
    }
}
