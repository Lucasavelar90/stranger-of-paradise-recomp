"""Generate the presenter on the existing 0.3.5 Android player sources."""
def add(s,swap,here,output):
    for name in ('frame_policy.h','session_clock.h','direct_layer.h'):
        output(name,(here/name).read_text('utf-8'))
    s=swap(s,'static void *present_loop(void *arg) {','''#include "session_clock.h"
#include "direct_layer.h"
static void *present_loop(void *arg) {''')
    s=swap(s,'    (void)arg;', '''    (void)arg;
    SopClock frame_clock={0};
    int eligible[BB_PRESENT_MAX_BUFFERS]={0};
    unsigned pool_size=0, idle_polls=0;''')
    s=swap(s,'            if (drop) {','''            // A stalled compositor must not hold all presentation slots.
            if(layer_ctx.active && (++idle_polls>=20 || drop)){
                if(!drop)layer_ctx.disabled=1;
                layer_reset();
            }
            if (drop) {''')
    s=swap(s,'        if (m.type == BB_PRESENT_HELLO) {','''        idle_polls=0;
        if (m.type == BB_PRESENT_HELLO) {
            pool_size=m.count;''')
    s=swap(s,'        } else if (m.type == BB_PRESENT_RESET) {','''        } else if (m.type == BB_PRESENT_RESET) {
            frame_clock=(SopClock){0};
            layer_reset();
            pool_size=m.count;
            memset(eligible,0,sizeof eligible);''')
    s=swap(s,'                AHardwareBuffer_describe(b, &d);','''                AHardwareBuffer_describe(b, &d);
                eligible[m.index]=d.width==1280 && d.height==720 && d.layers==1 &&
                    d.format==AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM &&
                    (d.usage & AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE) &&
                    (d.usage & 0x800ULL); // overlay usage in the S25 allocation''')
    s=swap(s,'            if (dirty || want_win != cur_win) {','''            if (dirty || want_win != cur_win) {
                frame_clock=(SopClock){0};
                layer_reset();''')
    s=swap(s,'            if (win_surf != EGL_NO_SURFACE && m.generation == cur_gen &&','''            int handed=0, paced=0;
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
            if (!handed && win_surf != EGL_NO_SURFACE && m.generation == cur_gen &&''')
    s=swap(s,'                if (!eglSwapBuffers(dpy, win_surf)) {','''                if(!paced && g_running)session_present(&frame_clock);
                layer_ctx.egl_frames++;
                if (eglSwapBuffers(dpy, win_surf)) {
                    layer_ctx.warm=1;
                } else {''')
    s=swap(s,'            send_msg(g_sock_fd, &rel);','            if(!handed)send_msg(g_sock_fd, &rel);')
    s=swap(s,'    present_loop(arg);','    layer_attach();\n    present_loop(arg);\n    layer_detach();')
    s=swap(s,'    pid_t owner = getpid();','    int policy_fd=session_create(target,warm);\n    pid_t owner = getpid();')
    s=swap(s,'        close(sv[0]); close(sv[1]);','        if(policy_fd>=0)close(policy_fd);\n        session_clear();\n        close(sv[0]); close(sv[1]);')
    s=swap(s,'        close(sv[0]);\n        char logdir','        close(sv[0]);\n        session_child(policy_fd);\n        char logdir')
    s=swap(s,'    g_child_pid = pid;', '    if(policy_fd>=0)close(policy_fd);\n    layer_setup(env,layer);\n    g_child_pid = pid;')
    s=swap(s,'    if (presentation_started) pthread_join(g_thread, NULL);','''    if (presentation_started) pthread_join(g_thread, NULL);
    session_clear();
    layer_destroy(env);''')
    return s
