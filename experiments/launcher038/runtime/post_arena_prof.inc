// Offline-compiled post-ARENA Vulkan pass/draw/dispatch/submit profiler (SOP_POST_ARENA_PROF=1)
// Zero render-pass splits, zero vkCmdWriteTimestamp, dormant until combat frame draws >= threshold.
#include <sys/resource.h>
#include <sys/prctl.h>

#define SYM_ON_FLIP _ZN6Vulkan12FrameCapture6OnFlipEm

static atomic_int prof_enabled = 0;
static atomic_int prof_detail = 0;
static atomic_int prof_armed = 0;
static uint64_t prof_arm_draws = 600u;

// Sparse async per-pass GPU timestamp profiler (SOP_PASS_GPU_PROF=1, zero splits, non-blocking harvest)
#define PROF_PASS_NQ 2048u
#define PROF_PASS_WIN_BUDGET 320u
#define PROF_PASS_MAX_VIEWS 512u
#define PROF_PASS_MAX_BUCKETS 256u
#define PROF_SH_TAB_SIZE 8192u

static atomic_int prof_pass_gpu_enabled = 0;
static atomic_int prof_dump_hot_spv = 0;
static void *prof_pass_dev = NULL;
static uint64_t prof_pass_qpool = 0;
static float prof_pass_ns_per_tick = 52.083332f;
static uint64_t prof_pass_ts_mask = UINT64_C(0xffffffffffff);
static int32_t (*prof_vk_create_qp)(void*, const void*, const void*, uint64_t*) = NULL;
static void    (*prof_vk_cmd_reset_qp)(void*, uint64_t, uint32_t, uint32_t) = NULL;
static void    (*prof_vk_cmd_write_ts)(void*, uint32_t, uint64_t, uint32_t) = NULL;
static int32_t (*prof_vk_get_qp_res)(void*, uint64_t, uint32_t, uint32_t, size_t, void*, uint64_t, uint32_t) = NULL;
static int32_t (*prof_real_create_shader_module)(void*, const void*, const void*, uint64_t*) = NULL;
static void    (*prof_real_cmd_bind_pipe)(void*, uint32_t, uint64_t) = NULL;

typedef struct {
    uint64_t key;
    uint64_t h0; // shader hash (or fs_hash for pipe)
    uint64_t h1; // 0 (or vs_hash for pipe)
    void    *spv;
    uint32_t spv_bytes;
    uint8_t  dumped;
} ProfShEntry;

static pthread_mutex_t prof_sh_mu = PTHREAD_MUTEX_INITIALIZER;
static ProfShEntry prof_mod_tab[PROF_SH_TAB_SIZE];
static ProfShEntry prof_pipe_tab[PROF_SH_TAB_SIZE];

typedef struct {
    uint64_t fs, vs;
    uint32_t draws;
} ProfPassShUse;

typedef struct {
    uint64_t frame;
    uint64_t rec_done_ns;
    uint64_t t0, t1;
    uint64_t gap_cpy_b;
    double   gpu_us, gap_us;
    uint32_t win, rp_seq, sub_seq, cb_tag;
    uint32_t w, h, cc, c0_id, dv_id;
    uint8_t  c_load, c_store, d_load, d_store, same_fb, is_rp;
    uint32_t draws, bar_in, gap_dsp, gap_bars, gap_cpy_img;
    ProfPassShUse sh[4];
    _Atomic int done;
    int      valid;
} ProfPassRec;

typedef struct {
    uint32_t w, h, cc, c0_id, dv_id;
    uint8_t  c_load, c_store, d_load, d_store;
    uint32_t count, same_fb_cnt, one_draw_cnt;
    uint64_t draws;
    double   gpu_us, max_gpu_us, gap_us;
} ProfPassBucket;

static ProfPassRec prof_pass_recs[PROF_PASS_NQ];
static _Atomic uint32_t prof_pass_alloc = 0;
static _Atomic int32_t  prof_pass_win_rem = 0;
static _Atomic uint32_t prof_pass_cur_win = 0;
static _Atomic uint32_t prof_pass_win_rp_seq = 0;
static _Atomic uint32_t prof_pass_win_triggered = 0;
static _Atomic uint32_t prof_sub_seq = 0;
static uint32_t prof_pass_harvest_head = 0;
static uint64_t prof_pass_prev_t1 = 0;
static uint32_t prof_pass_prev_win = 0xffffffffu;
static int      prof_pass_prev_valid = 0;
static pthread_mutex_t prof_pass_harvest_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t prof_pass_view_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t prof_pass_views[PROF_PASS_MAX_VIEWS];
static uint32_t prof_pass_nviews = 0;
static ProfPassBucket prof_pass_buckets[PROF_PASS_MAX_BUCKETS];
static uint32_t prof_pass_nbuckets = 0;

static __thread uint32_t prof_tls_pass_slot = 0; // 1-based into prof_pass_recs
static __thread void    *prof_tls_pass_cb = NULL;
static __thread uint64_t prof_tls_cur_gfx_pipe = 0;
static __thread uint32_t prof_tls_in_rp_bars = 0;
static __thread uint32_t prof_tls_gap_dsp = 0;
static __thread uint32_t prof_tls_gap_bars = 0;
static __thread uint64_t prof_tls_gap_cpy_b = 0;
static __thread uint32_t prof_tls_gap_cpy_img = 0;

static void (*real_on_flip)(uint64_t) = NULL;
static pthread_mutex_t prof_flip_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t prof_last_flip_ns = 0;
static _Atomic uint64_t prof_last_flip_ns_atomic = 0;
static _Atomic uint64_t prof_first_cmd_ns_atomic = 0;
static _Atomic uint64_t prof_last_cmd_ns_atomic = 0;
static uint64_t prof_total_flips = 0;
static _Atomic uint64_t prof_call_log_budget = 60u;

static __thread char prof_tname[20] = {0};
static __thread int prof_tname_ok = 0;
static __thread uint64_t prof_tls_rp_draws = 0;
static __thread uint32_t prof_tls_in_rp = 0;
static __thread uint64_t prof_tls_prev_c0 = 0;
static __thread uint64_t prof_tls_prev_dep = 0;
static __thread uint32_t prof_tls_prev_cc = 0;

static inline const char *prof_thread_name(void) {
    if (!prof_tname_ok) {
        memset(prof_tname, 0, sizeof(prof_tname));
        if (prctl(PR_GET_NAME, (unsigned long)prof_tname, 0, 0, 0) != 0 || !prof_tname[0]) {
            snprintf(prof_tname, sizeof(prof_tname), "tid_%d", (int)gettid());
        }
        prof_tname[15] = '\0';
        prof_tname_ok = 1;
    }
    return prof_tname;
}

static inline int prof_is_gpucomm_thread(const char *nm) {
    return strstr(nm, "Gpu") != NULL;
}

static inline uint64_t prof_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static inline void prof_rusage_thread(uint64_t *user_us, uint64_t *sys_us, uint64_t *nvcsw, uint64_t *nivcsw) {
    struct rusage ru;
    if (getrusage(RUSAGE_THREAD, &ru) == 0) {
        *user_us = (uint64_t)ru.ru_utime.tv_sec * UINT64_C(1000000) + (uint64_t)ru.ru_utime.tv_usec;
        *sys_us  = (uint64_t)ru.ru_stime.tv_sec * UINT64_C(1000000) + (uint64_t)ru.ru_stime.tv_usec;
        *nvcsw   = (uint64_t)ru.ru_nvcsw;
        *nivcsw  = (uint64_t)ru.ru_nivcsw;
    } else {
        *user_us = *sys_us = *nvcsw = *nivcsw = 0;
    }
}

typedef struct {
    _Atomic uint64_t rp_begins;
    _Atomic uint64_t rp_ends;
    _Atomic uint64_t rp_zero;
    _Atomic uint64_t rp_one;
    _Atomic uint64_t rp_small;
    _Atomic uint64_t rp_multi;
    _Atomic uint64_t draws_dir;
    _Atomic uint64_t draws_ind;
    _Atomic uint64_t dispatches;
    _Atomic uint64_t barriers;
    _Atomic uint64_t copy_buf_bytes;
    _Atomic uint64_t copy_img_calls;
    _Atomic uint64_t submits;
    _Atomic uint64_t submits_gpucomm;
    _Atomic uint64_t submit_cbs;
    _Atomic uint64_t submit_wsems;
    _Atomic uint64_t submit_ns;
    _Atomic uint64_t submit_gpucomm_ns;
    _Atomic uint64_t submit_user_us;
    _Atomic uint64_t submit_sys_us;
    _Atomic uint64_t submit_nvcsw;
    _Atomic uint64_t submit_nivcsw;
    _Atomic uint64_t sem_waits;
    _Atomic uint64_t sem_wait_gpucomm;
    _Atomic uint64_t sem_wait_ns;
    _Atomic uint64_t sem_wait_gpucomm_ns;
    _Atomic uint64_t sem_wait_user_us;
    _Atomic uint64_t sem_wait_sys_us;
    _Atomic uint64_t sem_wait_nvcsw;
    _Atomic uint64_t fence_waits;
    _Atomic uint64_t fence_wait_ns;
    _Atomic uint64_t fence_wait_sys_us;
    _Atomic uint64_t pipe_creates;
    _Atomic uint64_t pipe_ns;
    _Atomic uint64_t pipe_sys_us;
    // Detailed timing & render-pass anatomy (when SOP_PROF_DETAIL=1)
    _Atomic uint64_t draw_ns;
    _Atomic uint64_t dsp_ns;
    _Atomic uint64_t rp_ns;
    _Atomic uint64_t bar_ns;
    _Atomic uint64_t cpy_ns;
    _Atomic uint64_t rp_same_fb;
    _Atomic uint64_t rp_col_load;
    _Atomic uint64_t rp_col_store;
    _Atomic uint64_t rp_dep_load;
    _Atomic uint64_t rp_dep_store;
    _Atomic uint64_t bar_in_rp;
    _Atomic uint64_t gc_u_us;
    _Atomic uint64_t gc_s_us;
    _Atomic uint64_t gc_sw;
    _Atomic uint64_t fl_u_us;
    _Atomic uint64_t fl_s_us;
    _Atomic uint64_t fl_sw;
} ProfFrameCounters;

static ProfFrameCounters prof_cur;

typedef struct {
    uint64_t frame;
    double   dt_ms;
    uint64_t rp;
    uint64_t rp_zero, rp_one, rp_small, rp_multi;
    uint64_t drw_dir;
    uint64_t drw_ind;
    uint64_t dsp;
    uint64_t bar;
    uint64_t subs;
    uint64_t subs_gpucomm;
    uint64_t cbs;
    uint64_t wsems;
    uint64_t sub_ns;
    uint64_t sub_gpucomm_ns;
    uint64_t sub_user_us;
    uint64_t sub_sys_us;
    uint64_t sub_nvcsw;
    uint64_t sem_waits;
    uint64_t sem_wait_gpucomm;
    uint64_t wait_ns;
    uint64_t wait_gpucomm_ns;
    uint64_t wait_sys_us;
    uint64_t wait_nvcsw;
    uint64_t pipe_cnt;
    uint64_t pipe_ns;
    uint64_t copy_bytes;
    uint64_t copy_imgs;
    uint64_t draw_ns, dsp_ns, rp_ns, bar_ns, cpy_ns;
    uint64_t rp_same_fb, rp_col_load, rp_col_store, rp_dep_load, rp_dep_store, bar_in_rp;
    uint64_t gc_u_us, gc_s_us, gc_sw, fl_u_us, fl_s_us, fl_sw;
    double   t_first_cmd_ms, t_last_cmd_ms;
} ProfFrameSample;

typedef struct {
    uint64_t n;
    double   sum_ms;
    double   rp, rp_zero, rp_one, rp_small, rp_multi;
    double   drw_dir, drw_ind, dsp, bar;
    double   subs, subs_gpucomm, cbs, wsems, sub_ms, sub_gpucomm_ms, sub_user_ms, sub_sys_ms, sub_nvcsw;
    double   sem_waits, sem_wait_gpucomm, wait_ms, wait_gpucomm_ms, wait_sys_ms, wait_nvcsw;
    double   pipe_cnt, pipe_ms;
    double   copy_kb, copy_imgs;
    double   draw_ms, dsp_ms, rp_ms, bar_ms, cpy_ms;
    double   rp_same_fb, rp_col_load, rp_col_store, rp_dep_load, rp_dep_store, bar_in_rp;
    double   gc_u_ms, gc_s_ms, gc_sw, fl_u_ms, fl_s_ms, fl_sw;
    double   first_cmd_ms, last_cmd_ms;
} ProfBin;

#define PROF_TOP_SLOW 12u
static ProfBin prof_bins[3]; // 0: <=55ms (FAST), 1: 55..85ms (MID), 2: >=85ms (SLOW)
static ProfFrameSample prof_slowest[PROF_TOP_SLOW];
static uint64_t prof_armed_frames = 0;

static void prof_record_frame(const ProfFrameSample *s) {
    int bi = (s->dt_ms <= 55.0) ? 0 : (s->dt_ms < 85.0 ? 1 : 2);
    ProfBin *b = &prof_bins[bi];
    b->n++;
    b->sum_ms      += s->dt_ms;
    b->rp          += (double)s->rp;
    b->rp_zero     += (double)s->rp_zero;
    b->rp_one      += (double)s->rp_one;
    b->rp_small    += (double)s->rp_small;
    b->rp_multi    += (double)s->rp_multi;
    b->drw_dir     += (double)s->drw_dir;
    b->drw_ind     += (double)s->drw_ind;
    b->dsp         += (double)s->dsp;
    b->bar         += (double)s->bar;
    b->subs        += (double)s->subs;
    b->subs_gpucomm += (double)s->subs_gpucomm;
    b->cbs         += (double)s->cbs;
    b->wsems       += (double)s->wsems;
    b->sub_ms      += (double)s->sub_ns / 1e6;
    b->sub_gpucomm_ms += (double)s->sub_gpucomm_ns / 1e6;
    b->sub_user_ms += (double)s->sub_user_us / 1e3;
    b->sub_sys_ms  += (double)s->sub_sys_us / 1e3;
    b->sub_nvcsw   += (double)s->sub_nvcsw;
    b->sem_waits   += (double)s->sem_waits;
    b->sem_wait_gpucomm += (double)s->sem_wait_gpucomm;
    b->wait_ms     += (double)s->wait_ns / 1e6;
    b->wait_gpucomm_ms += (double)s->wait_gpucomm_ns / 1e6;
    b->wait_sys_ms += (double)s->wait_sys_us / 1e3;
    b->wait_nvcsw  += (double)s->wait_nvcsw;
    b->pipe_cnt    += (double)s->pipe_cnt;
    b->pipe_ms     += (double)s->pipe_ns / 1e6;
    b->copy_kb     += (double)s->copy_bytes / 1024.0;
    b->copy_imgs   += (double)s->copy_imgs;
    b->draw_ms     += (double)s->draw_ns / 1e6;
    b->dsp_ms      += (double)s->dsp_ns / 1e6;
    b->rp_ms       += (double)s->rp_ns / 1e6;
    b->bar_ms      += (double)s->bar_ns / 1e6;
    b->cpy_ms      += (double)s->cpy_ns / 1e6;
    b->rp_same_fb  += (double)s->rp_same_fb;
    b->rp_col_load += (double)s->rp_col_load;
    b->rp_col_store += (double)s->rp_col_store;
    b->rp_dep_load += (double)s->rp_dep_load;
    b->rp_dep_store += (double)s->rp_dep_store;
    b->bar_in_rp   += (double)s->bar_in_rp;
    b->gc_u_ms     += (double)s->gc_u_us / 1e3;
    b->gc_s_ms     += (double)s->gc_s_us / 1e3;
    b->gc_sw       += (double)s->gc_sw;
    b->fl_u_ms     += (double)s->fl_u_us / 1e3;
    b->fl_s_ms     += (double)s->fl_s_us / 1e3;
    b->fl_sw       += (double)s->fl_sw;
    b->first_cmd_ms += s->t_first_cmd_ms;
    b->last_cmd_ms  += s->t_last_cmd_ms;

    size_t min_idx = 0;
    for (size_t i = 1; i < PROF_TOP_SLOW; ++i) {
        if (prof_slowest[i].dt_ms < prof_slowest[min_idx].dt_ms) min_idx = i;
    }
    if (s->dt_ms > prof_slowest[min_idx].dt_ms) {
        prof_slowest[min_idx] = *s;
    }
}

static void prof_pass_harvest(int force_exit);

static uint32_t prof_intern_view(uint64_t v) {
    if (!v) return 0;
    pthread_mutex_lock(&prof_pass_view_mu);
    for (uint32_t i = 0; i < prof_pass_nviews; ++i) {
        if (prof_pass_views[i] == v) {
            pthread_mutex_unlock(&prof_pass_view_mu);
            return i + 1u;
        }
    }
    if (prof_pass_nviews < PROF_PASS_MAX_VIEWS) {
        uint32_t id = ++prof_pass_nviews;
        prof_pass_views[id - 1u] = v;
        pthread_mutex_unlock(&prof_pass_view_mu);
        return id;
    }
    pthread_mutex_unlock(&prof_pass_view_mu);
    return 0x1000u | (uint32_t)((v >> 4) & 0xfffu);
}

static void prof_pass_bucket_add(const ProfPassRec *r) {
    for (uint32_t i = 0; i < prof_pass_nbuckets; ++i) {
        ProfPassBucket *b = &prof_pass_buckets[i];
        if (b->w == r->w && b->h == r->h && b->cc == r->cc &&
            b->c0_id == r->c0_id && b->dv_id == r->dv_id &&
            b->c_load == r->c_load && b->c_store == r->c_store &&
            b->d_load == r->d_load && b->d_store == r->d_store) {
            b->count++;
            if (r->same_fb) b->same_fb_cnt++;
            if (r->draws == 1u) b->one_draw_cnt++;
            b->draws += r->draws;
            b->gpu_us += r->gpu_us;
            if (r->gpu_us > b->max_gpu_us) b->max_gpu_us = r->gpu_us;
            b->gap_us += r->gap_us;
            return;
        }
    }
    if (prof_pass_nbuckets < PROF_PASS_MAX_BUCKETS) {
        ProfPassBucket *b = &prof_pass_buckets[prof_pass_nbuckets++];
        b->w = r->w; b->h = r->h; b->cc = r->cc;
        b->c0_id = r->c0_id; b->dv_id = r->dv_id;
        b->c_load = r->c_load; b->c_store = r->c_store;
        b->d_load = r->d_load; b->d_store = r->d_store;
        b->count = 1u;
        b->same_fb_cnt = r->same_fb ? 1u : 0u;
        b->one_draw_cnt = (r->draws == 1u) ? 1u : 0u;
        b->draws = r->draws;
        b->gpu_us = r->gpu_us;
        b->max_gpu_us = r->gpu_us;
        b->gap_us = r->gap_us;
    }
}

static void prof_pass_init_gpu(void *dev, void *phys, void **disp, void *(*get_proc)(void *, const char *)) {
    if (!atomic_load_explicit(&prof_pass_gpu_enabled, memory_order_relaxed)) return;
    prof_vk_create_qp = (int32_t (*)(void*, const void*, const void*, uint64_t*))get_proc(dev, "vkCreateQueryPool");
    prof_vk_cmd_reset_qp = (void (*)(void*, uint64_t, uint32_t, uint32_t))get_proc(dev, "vkCmdResetQueryPool");
    prof_vk_cmd_write_ts = (void (*)(void*, uint32_t, uint64_t, uint32_t))get_proc(dev, "vkCmdWriteTimestamp");
    prof_vk_get_qp_res = (int32_t (*)(void*, uint64_t, uint32_t, uint32_t, size_t, void*, uint64_t, uint32_t))get_proc(dev, "vkGetQueryPoolResults");
    if (!prof_vk_create_qp || !prof_vk_cmd_reset_qp || !prof_vk_cmd_write_ts || !prof_vk_get_qp_res) {
        fprintf(stderr, "SOP pass_gpu_prof: missing VK query entrypoints\n");
        atomic_store_explicit(&prof_pass_gpu_enabled, 0, memory_order_relaxed);
        return;
    }
    uint32_t ts_ok = 1u, vbits = 48u;
    float period = 52.083332f;
    if (phys && disp[0x30 / 8]) {
        uint8_t props[832];
        memset(props, 0, sizeof(props));
        void (*get_props)(void*, void*) = (void (*)(void*, void*))disp[0x30 / 8];
        get_props(phys, props);
        memcpy(&ts_ok, props + 716, sizeof(ts_ok));
        memcpy(&period, props + 720, sizeof(period));
    }
    if (phys && disp[0x40 / 8]) {
        void (*get_qfp)(void*, uint32_t*, void*) = (void (*)(void*, uint32_t*, void*))disp[0x40 / 8];
        uint32_t nqf = 8;
        uint8_t qfp[8 * 24];
        memset(qfp, 0, sizeof(qfp));
        get_qfp(phys, &nqf, qfp);
        if (nqf > 0) {
            uint32_t vb = 0;
            memcpy(&vb, qfp + 8, sizeof(vb));
            if (vb > 0 && vb <= 64) vbits = vb;
        }
    }
    if (!ts_ok || period <= 0.0f) {
        fprintf(stderr, "SOP pass_gpu_prof: timestamps unsupported (ok=%u period=%f)\n", ts_ok, period);
        atomic_store_explicit(&prof_pass_gpu_enabled, 0, memory_order_relaxed);
        return;
    }
    struct {
        uint32_t sType, pad0;
        const void *pNext;
        uint32_t flags, queryType, queryCount, pipelineStatistics;
    } qci = { 11u /* VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO */, 0u, NULL, 0u, 2u /* TIMESTAMP */, 2u * PROF_PASS_NQ, 0u };
    uint64_t qp = 0;
    int32_t rc = prof_vk_create_qp(dev, &qci, NULL, &qp);
    if (rc != 0 || !qp) {
        fprintf(stderr, "SOP pass_gpu_prof: vkCreateQueryPool failed rc=%d\n", rc);
        atomic_store_explicit(&prof_pass_gpu_enabled, 0, memory_order_relaxed);
        return;
    }
    prof_pass_dev = dev;
    prof_pass_ns_per_tick = period;
    prof_pass_ts_mask = (vbits >= 64u) ? UINT64_MAX : ((UINT64_C(1) << vbits) - 1u);
    __atomic_store_n(&prof_pass_qpool, qp, __ATOMIC_RELEASE);
    fprintf(stderr, "SOP pass_gpu_prof: enabled qpool=%llu nq=%u period=%.4fns bits=%u\n",
            (unsigned long long)qp, PROF_PASS_NQ, period, vbits);
}

static void prof_pass_harvest(int force_exit) {
    uint64_t qp = __atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE);
    if (!qp || !prof_pass_dev) return;
    if (force_exit) {
        pthread_mutex_lock(&prof_pass_harvest_mu);
    } else if (pthread_mutex_trylock(&prof_pass_harvest_mu) != 0) {
        return;
    }
    uint32_t n = atomic_load_explicit(&prof_pass_alloc, memory_order_acquire);
    if (n > PROF_PASS_NQ) n = PROF_PASS_NQ;
    uint64_t now = prof_now_ns();
    uint32_t lim = force_exit ? PROF_PASS_NQ : 64u;
    for (uint32_t steps = 0; prof_pass_harvest_head < n && steps < lim; ++steps) {
        ProfPassRec *r = &prof_pass_recs[prof_pass_harvest_head];
        int done = atomic_load_explicit(&r->done, memory_order_acquire);
        if (!done) {
            if (force_exit || prof_pass_harvest_head + 16u < n) {
                prof_pass_harvest_head++;
                continue;
            }
            break;
        }
        if (!force_exit && now > r->rec_done_ns && (now - r->rec_done_ns) < UINT64_C(450000000)) break;
        uint64_t v[4] = {0, 0, 0, 0};
        int32_t rc = prof_vk_get_qp_res(prof_pass_dev, qp, prof_pass_harvest_head * 2u, 2u,
                                        sizeof(v), v, 16u, 5u /* VK_QUERY_RESULT_64_BIT | WITH_AVAILABILITY_BIT */);
        if (rc == 0 && v[1] && v[3]) {
            uint64_t dt = (v[2] - v[0]) & prof_pass_ts_mask;
            double gpu_us = (double)dt * (double)prof_pass_ns_per_tick / 1000.0;
            double gap_us = 0.0;
            if (prof_pass_prev_valid && prof_pass_prev_win == r->win) {
                uint64_t gdt = (v[0] - prof_pass_prev_t1) & prof_pass_ts_mask;
                double gus = (double)gdt * (double)prof_pass_ns_per_tick / 1000.0;
                if (gus < 250000.0) gap_us = gus;
            }
            r->t0 = v[0];
            r->t1 = v[2];
            r->gpu_us = gpu_us;
            r->gap_us = gap_us;
            r->valid = 1;
            prof_pass_prev_t1 = v[2];
            prof_pass_prev_win = r->win;
            prof_pass_prev_valid = 1;
            prof_pass_bucket_add(r);
            if (r->sh[0].fs || r->sh[0].vs || gpu_us >= 200.0) {
                char shbuf[192];
                size_t sp = 0;
                for (int k = 0; k < 4 && r->sh[k].draws > 0; ++k) {
                    int nwr = snprintf(shbuf + sp, sizeof(shbuf) - sp, "%s%08x/%08x:%u",
                                       k ? "," : "",
                                       (uint32_t)(r->sh[k].fs >> 32),
                                       (uint32_t)(r->sh[k].vs >> 32),
                                       r->sh[k].draws);
                    if (nwr > 0 && sp + (size_t)nwr < sizeof(shbuf)) sp += (size_t)nwr;
                }
                if (atomic_load_explicit(&prof_dump_hot_spv, memory_order_relaxed) && gpu_us >= 400.0) {
                    // Dump FS/VS SPIR-V for hot passes if captured
                    pthread_mutex_lock(&prof_sh_mu);
                    for (int k = 0; k < 4 && r->sh[k].draws > 0; ++k) {
                        uint64_t targets[2] = { r->sh[k].fs, r->sh[k].vs };
                        const char *stags[2] = { "fs", "vs" };
                        for (int t = 0; t < 2; ++t) {
                            if (!targets[t]) continue;
                            for (uint32_t s = 0; s < PROF_SH_TAB_SIZE; ++s) {
                                ProfShEntry *e = &prof_mod_tab[s];
                                if (e->key && e->h0 == targets[t] && e->spv && !e->dumped) {
                                    e->dumped = 1;
                                    char fname[96];
                                    snprintf(fname, sizeof(fname), "%s_%016llx.spv", stags[t], (unsigned long long)targets[t]);
                                    FILE *fp = fopen(fname, "wb");
                                    if (fp) {
                                        fwrite(e->spv, 1, e->spv_bytes, fp);
                                        fclose(fp);
                                        fprintf(stderr, "SOP hot_spv: %s (%u bytes) gpu=%.1fus\n", fname, e->spv_bytes, gpu_us);
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    pthread_mutex_unlock(&prof_sh_mu);
                }
                fprintf(stderr,
                        "SOP pass w=%u i=%u f=%llu sub=%u cb=%04x sz=%ux%u cc=%u c0=%u dv=%u op=%u%u%u%u "
                        "sfb=%u drw=%u bin=%u gdsp=%u gbar=%u gckb=%llu gpu_us=%.1f gap_us=%.1f sh=%s\n",
                        r->win, r->rp_seq, (unsigned long long)r->frame, r->sub_seq, r->cb_tag,
                        r->w, r->h, r->cc, r->c0_id, r->dv_id,
                        r->c_load, r->c_store, r->d_load, r->d_store,
                        r->same_fb, r->draws, r->bar_in,
                        r->gap_dsp, r->gap_bars, (unsigned long long)(r->gap_cpy_b / 1024u),
                        gpu_us, gap_us, sp ? shbuf : "-");
            } else {
                fprintf(stderr,
                        "SOP pass w=%u i=%u f=%llu sub=%u cb=%04x sz=%ux%u cc=%u c0=%u dv=%u op=%u%u%u%u "
                        "sfb=%u drw=%u bin=%u gdsp=%u gbar=%u gckb=%llu gpu_us=%.1f gap_us=%.1f\n",
                        r->win, r->rp_seq, (unsigned long long)r->frame, r->sub_seq, r->cb_tag,
                        r->w, r->h, r->cc, r->c0_id, r->dv_id,
                        r->c_load, r->c_store, r->d_load, r->d_store,
                        r->same_fb, r->draws, r->bar_in,
                        r->gap_dsp, r->gap_bars, (unsigned long long)(r->gap_cpy_b / 1024u),
                        gpu_us, gap_us);
            }
        } else if (!force_exit && rc == 1 /* VK_NOT_READY */ &&
                   now > r->rec_done_ns && (now - r->rec_done_ns) < UINT64_C(1500000000)) {
            break;
        }
        prof_pass_harvest_head++;
    }
    if (force_exit && prof_pass_nbuckets > 0) {
        // Sort buckets in place by total gpu_us descending
        for (uint32_t i = 0; i < prof_pass_nbuckets; ++i) {
            for (uint32_t k = i + 1u; k < prof_pass_nbuckets; ++k) {
                if (prof_pass_buckets[k].gpu_us > prof_pass_buckets[i].gpu_us) {
                    ProfPassBucket tmp = prof_pass_buckets[i];
                    prof_pass_buckets[i] = prof_pass_buckets[k];
                    prof_pass_buckets[k] = tmp;
                }
            }
        }
        uint32_t show = prof_pass_nbuckets < 30u ? prof_pass_nbuckets : 30u;
        fprintf(stderr, "SOP pass_targets: buckets=%u harvested=%u alloc=%u\n",
                prof_pass_nbuckets, prof_pass_harvest_head, atomic_load_explicit(&prof_pass_alloc, memory_order_relaxed));
        for (uint32_t i = 0; i < show; ++i) {
            const ProfPassBucket *b = &prof_pass_buckets[i];
            fprintf(stderr,
                    "SOP pass_tgt #%u sz=%ux%u cc=%u c0=%u dv=%u op=%u%u%u%u n=%u drw=%llu(1:%u) sfb=%u gpu_ms=%.3f(avg=%.1fus,max=%.1fus) pre_gap_ms=%.3f\n",
                    i, b->w, b->h, b->cc, b->c0_id, b->dv_id,
                    b->c_load, b->c_store, b->d_load, b->d_store,
                    b->count, (unsigned long long)b->draws, b->one_draw_cnt, b->same_fb_cnt,
                    b->gpu_us / 1000.0, b->gpu_us / (double)b->count, b->max_gpu_us, b->gap_us / 1000.0);
        }
    }
    pthread_mutex_unlock(&prof_pass_harvest_mu);
}

static void prof_dump_summary(const char *tag) {
    if (!atomic_load_explicit(&prof_enabled, memory_order_relaxed)) return;
    if (strcmp(tag, "exit") == 0) prof_pass_harvest(1);
    pthread_mutex_lock(&prof_flip_mu);
    const char *names[3] = {"FAST<=55", "MID55-85", "SLOW>=85"};
    fprintf(stderr, "SOP post_arena_prof (%s): armed=%u armed_frames=%llu total_flips=%llu\n",
            tag, atomic_load_explicit(&prof_armed, memory_order_relaxed),
            (unsigned long long)prof_armed_frames, (unsigned long long)prof_total_flips);
    for (int i = 0; i < 3; ++i) {
        ProfBin *b = &prof_bins[i];
        if (!b->n) continue;
        double d = (double)b->n;
        fprintf(stderr,
                "SOP prof_bin %s n=%llu avg=%.2fms rp=%.1f(0:%.1f,1:%.1f,2-4:%.1f,5+:%.1f) dir=%.1f ind=%.1f dsp=%.1f bar=%.1f "
                "sub=%.1f(g=%.1f,cb=%.1f,ws=%.1f) sub_ms=%.2f(g=%.2f,u=%.2f,s=%.2f,sw=%.1f) "
                "sw_n=%.1f(g=%.1f) wait_ms=%.2f(g=%.2f,s=%.2f,sw=%.1f) pipe=%.2f(%.2fms) cpy_kb=%.0f cpy_img=%.1f\n",
                names[i], (unsigned long long)b->n, b->sum_ms / d,
                b->rp / d, b->rp_zero / d, b->rp_one / d, b->rp_small / d, b->rp_multi / d,
                b->drw_dir / d, b->drw_ind / d, b->dsp / d, b->bar / d,
                b->subs / d, b->subs_gpucomm / d, b->cbs / d, b->wsems / d,
                b->sub_ms / d, b->sub_gpucomm_ms / d, b->sub_user_ms / d, b->sub_sys_ms / d, b->sub_nvcsw / d,
                b->sem_waits / d, b->sem_wait_gpucomm / d, b->wait_ms / d, b->wait_gpucomm_ms / d,
                b->wait_sys_ms / d, b->wait_nvcsw / d, b->pipe_cnt / d, b->pipe_ms / d,
                b->copy_kb / d, b->copy_imgs / d);
        if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
            fprintf(stderr,
                    "SOP prof_detail %s cmd_ms=(drw=%.2f,dsp=%.2f,rp=%.2f,bar=%.2f,cpy=%.2f) "
                    "rp_anat=(same_fb=%.1f,cL=%.1f,cS=%.1f,dL=%.1f,dS=%.1f,bar_in=%.1f) "
                    "cpu=(gc_u=%.2f,gc_s=%.2f,gc_sw=%.1f,fl_u=%.2f,fl_s=%.2f,fl_sw=%.1f) span=(%.2f..%.2fms)\n",
                    names[i],
                    b->draw_ms / d, b->dsp_ms / d, b->rp_ms / d, b->bar_ms / d, b->cpy_ms / d,
                    b->rp_same_fb / d, b->rp_col_load / d, b->rp_col_store / d,
                    b->rp_dep_load / d, b->rp_dep_store / d, b->bar_in_rp / d,
                    b->gc_u_ms / d, b->gc_s_ms / d, b->gc_sw / d,
                    b->fl_u_ms / d, b->fl_s_ms / d, b->fl_sw / d,
                    b->first_cmd_ms / d, b->last_cmd_ms / d);
        }
    }
    if (strcmp(tag, "exit") == 0 || (prof_armed_frames >= 200u && (prof_armed_frames % 100u) == 0u)) {
        for (size_t i = 0; i < PROF_TOP_SLOW; ++i) {
            const ProfFrameSample *s = &prof_slowest[i];
            if (s->dt_ms <= 0.0) continue;
            fprintf(stderr,
                    "SOP prof_slow f=%llu dt=%.2fms rp=%llu dir=%llu ind=%llu dsp=%llu bar=%llu "
                    "sub=%llu(cb=%llu) sub=%.2fms(u=%.2f,s=%.2f,sw=%llu) sw=%llu/%.2fms pipe=%llu(%.2fms) cpy_kb=%llu\n",
                    (unsigned long long)s->frame, s->dt_ms,
                    (unsigned long long)s->rp, (unsigned long long)s->drw_dir, (unsigned long long)s->drw_ind,
                    (unsigned long long)s->dsp, (unsigned long long)s->bar,
                    (unsigned long long)s->subs, (unsigned long long)s->cbs,
                    (double)s->sub_ns / 1e6, (double)s->sub_user_us / 1e3, (double)s->sub_sys_us / 1e3, (unsigned long long)s->sub_nvcsw,
                    (unsigned long long)s->sem_waits, (double)s->wait_ns / 1e6,
                    (unsigned long long)s->pipe_cnt, (double)s->pipe_ns / 1e6,
                    (unsigned long long)(s->copy_bytes / 1024u));
        }
    }
    pthread_mutex_unlock(&prof_flip_mu);
}

typedef struct {
    uint32_t sType;
    uint32_t pad0;
    const void *pNext;
    uint32_t waitSemaphoreCount;
    uint32_t pad1;
    const void *pWaitSemaphores;
    const void *pWaitDstStageMask;
    uint32_t commandBufferCount;
    uint32_t pad2;
    const void *pCommandBuffers;
    uint32_t signalSemaphoreCount;
    uint32_t pad3;
    const void *pSignalSemaphores;
} ProfVkSubmitInfo;

typedef struct {
    uint32_t sType;
    uint32_t pad0;
    const void *pNext;
    uint64_t imageView;
    uint32_t imageLayout;
    uint32_t resolveMode;
    uint64_t resolveImageView;
    uint32_t resolveImageLayout;
    uint32_t loadOp;
    uint32_t storeOp;
    uint32_t clearValue[4];
    uint32_t pad1;
} ProfVkRenderingAttachmentInfo;

typedef struct {
    uint32_t sType;
    uint32_t pad0;
    const void *pNext;
    uint32_t flags;
    int32_t  x, y;
    uint32_t w, h;
    uint32_t layerCount;
    uint32_t viewMask;
    uint32_t colorAttachmentCount;
    const ProfVkRenderingAttachmentInfo *pColorAttachments;
    const ProfVkRenderingAttachmentInfo *pDepthAttachment;
    const ProfVkRenderingAttachmentInfo *pStencilAttachment;
} ProfVkRenderingInfo;

typedef struct {
    uint32_t sType;
    uint32_t pad0;
    const void *pNext;
    uint32_t flags;
    uint32_t semaphoreCount;
    const uint64_t *pSemaphores;
    const uint64_t *pValues;
} ProfVkSemaphoreWaitInfo;

static void    (*prof_real_begin_rendering)(void*, const void*) = NULL;
static void    (*prof_real_end_rendering)(void*) = NULL;
static void    (*prof_real_begin_rp)(void*, const void*, uint32_t) = NULL;
static void    (*prof_real_end_rp)(void*) = NULL;
static void    (*prof_real_draw)(void*, uint32_t, uint32_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_draw_indexed)(void*, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) = NULL;
static void    (*prof_real_draw_indirect)(void*, uint64_t, uint64_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_draw_idx_indirect)(void*, uint64_t, uint64_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_draw_ind_count)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_draw_idx_ind_count)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_dispatch)(void*, uint32_t, uint32_t, uint32_t) = NULL;
static void    (*prof_real_dispatch_ind)(void*, uint64_t, uint64_t) = NULL;
static void    (*prof_real_barrier)(void*, uint32_t, uint32_t, uint32_t, uint32_t, const void*, uint32_t, const void*, uint32_t, const void*) = NULL;
static void    (*prof_real_barrier2)(void*, const void*) = NULL;
static void    (*prof_real_copy_buf)(void*, uint64_t, uint64_t, uint32_t, const UmaVkBufferCopy*) = NULL;
static void    (*prof_real_copy_buf_img)(void*, uint64_t, uint64_t, uint32_t, uint32_t, const void*) = NULL;
static int32_t (*prof_real_queue_submit)(void*, uint32_t, const ProfVkSubmitInfo*, uint64_t) = NULL;
static int32_t (*prof_real_queue_submit2)(void*, uint32_t, const void*, uint64_t) = NULL;
static int32_t (*prof_real_wait_sem)(void*, const void*, uint64_t) = NULL;
static int32_t (*prof_real_wait_fences)(void*, uint32_t, const uint64_t*, uint32_t, uint64_t) = NULL;
static int32_t (*prof_real_create_gfx_pipes)(void*, uint64_t, uint32_t, const void*, const void*, uint64_t*) = NULL;
static int32_t (*prof_real_create_comp_pipes)(void*, uint64_t, uint32_t, const void*, const void*, uint64_t*) = NULL;

static inline void prof_finish_tls_rp(void) {
    if (!prof_tls_in_rp) return;
    prof_tls_in_rp = 0;
    uint64_t drw = prof_tls_rp_draws;
    prof_tls_rp_draws = 0;
    if (atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        if (drw == 0) atomic_fetch_add_explicit(&prof_cur.rp_zero, 1, memory_order_relaxed);
        else if (drw == 1) atomic_fetch_add_explicit(&prof_cur.rp_one, 1, memory_order_relaxed);
        else if (drw <= 4) atomic_fetch_add_explicit(&prof_cur.rp_small, 1, memory_order_relaxed);
        else atomic_fetch_add_explicit(&prof_cur.rp_multi, 1, memory_order_relaxed);
    }
}

static inline void prof_mark_cmd_span(uint64_t t) {
    uint64_t z = 0;
    atomic_compare_exchange_strong_explicit(&prof_first_cmd_ns_atomic, &z, t, memory_order_relaxed, memory_order_relaxed);
    atomic_store_explicit(&prof_last_cmd_ns_atomic, t, memory_order_relaxed);
}

static void prof_hook_begin_rendering(void *cmd, const void *info) {
    atomic_fetch_add_explicit(&prof_cur.rp_begins, 1, memory_order_relaxed);
    prof_tls_rp_draws = 0;
    prof_tls_in_rp_bars = 0;
    prof_tls_in_rp = 1;
    int detail_on = atomic_load_explicit(&prof_detail, memory_order_relaxed);
    int armed = atomic_load_explicit(&prof_armed, memory_order_relaxed);
    int pass_on = armed && (__atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE) != 0);

    uint32_t rw = 0, rh = 0, cc = 0;
    uint64_t c0 = 0, dv = 0;
    uint8_t cl = 9, cs = 9, dl = 9, ds = 9, is_same = 0;
    if ((detail_on || pass_on) && armed) {
        const ProfVkRenderingInfo *ri = (const ProfVkRenderingInfo *)info;
        if (ri) {
            rw = ri->w; rh = ri->h;
            cc = ri->colorAttachmentCount;
            c0 = (cc > 0 && ri->pColorAttachments) ? ri->pColorAttachments[0].imageView : 0;
            dv = ri->pDepthAttachment ? ri->pDepthAttachment->imageView : 0;
            if (cc == prof_tls_prev_cc && c0 == prof_tls_prev_c0 && dv == prof_tls_prev_dep) {
                is_same = 1u;
                if (detail_on) atomic_fetch_add_explicit(&prof_cur.rp_same_fb, 1, memory_order_relaxed);
            }
            prof_tls_prev_cc = cc;
            prof_tls_prev_c0 = c0;
            prof_tls_prev_dep = dv;
            if (cc > 0 && ri->pColorAttachments) {
                cl = (uint8_t)(ri->pColorAttachments[0].loadOp & 0xfu);
                cs = (uint8_t)(ri->pColorAttachments[0].storeOp & 0xfu);
                if (detail_on) {
                    if (cl == 0u) atomic_fetch_add_explicit(&prof_cur.rp_col_load, 1, memory_order_relaxed);
                    if (cs == 0u) atomic_fetch_add_explicit(&prof_cur.rp_col_store, 1, memory_order_relaxed);
                }
            }
            if (ri->pDepthAttachment) {
                dl = (uint8_t)(ri->pDepthAttachment->loadOp & 0xfu);
                ds = (uint8_t)(ri->pDepthAttachment->storeOp & 0xfu);
                if (detail_on) {
                    if (dl == 0u) atomic_fetch_add_explicit(&prof_cur.rp_dep_load, 1, memory_order_relaxed);
                    if (ds == 0u) atomic_fetch_add_explicit(&prof_cur.rp_dep_store, 1, memory_order_relaxed);
                }
            }
        }
    }

    if (pass_on) {
        int32_t rem = atomic_load_explicit(&prof_pass_win_rem, memory_order_relaxed);
        while (rem > 0 && !atomic_compare_exchange_weak_explicit(&prof_pass_win_rem, &rem, rem - 1,
                                                                 memory_order_acq_rel, memory_order_relaxed)) {}
        if (rem > 0) {
            uint32_t j = atomic_fetch_add_explicit(&prof_pass_alloc, 1u, memory_order_relaxed);
            if (j < PROF_PASS_NQ) {
                uint64_t qp = __atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE);
                prof_vk_cmd_reset_qp(cmd, qp, 2u * j, 2u);
                prof_vk_cmd_write_ts(cmd, 0x00002000u /* BOTTOM_OF_PIPE */, qp, 2u * j);
                ProfPassRec *rec = &prof_pass_recs[j];
                rec->frame = prof_total_flips;
                rec->win = atomic_load_explicit(&prof_pass_cur_win, memory_order_relaxed);
                rec->rp_seq = atomic_fetch_add_explicit(&prof_pass_win_rp_seq, 1u, memory_order_relaxed);
                rec->sub_seq = atomic_load_explicit(&prof_sub_seq, memory_order_relaxed);
                rec->cb_tag = (uint32_t)((((uintptr_t)cmd >> 4) ^ ((uintptr_t)cmd >> 16)) & 0xffffu);
                rec->w = rw; rec->h = rh; rec->cc = cc;
                rec->c0_id = prof_intern_view(c0);
                rec->dv_id = prof_intern_view(dv);
                rec->c_load = cl; rec->c_store = cs;
                rec->d_load = dl; rec->d_store = ds;
                rec->same_fb = is_same;
                rec->is_rp = 0u;
                rec->gap_dsp = prof_tls_gap_dsp;
                rec->gap_bars = prof_tls_gap_bars;
                rec->gap_cpy_b = prof_tls_gap_cpy_b;
                rec->gap_cpy_img = prof_tls_gap_cpy_img;
                memset(rec->sh, 0, sizeof(rec->sh));
                atomic_store_explicit(&rec->done, 0, memory_order_relaxed);
                prof_tls_pass_slot = j + 1u;
                prof_tls_pass_cb = cmd;
            }
        }
        prof_tls_gap_dsp = 0;
        prof_tls_gap_bars = 0;
        prof_tls_gap_cpy_b = 0;
        prof_tls_gap_cpy_img = 0;
    }

    if (detail_on && armed) {
        uint64_t t0 = prof_now_ns();
        prof_mark_cmd_span(t0);
        prof_real_begin_rendering(cmd, info);
        atomic_fetch_add_explicit(&prof_cur.rp_ns, prof_now_ns() - t0, memory_order_relaxed);
        return;
    }
    prof_real_begin_rendering(cmd, info);
}
static void prof_hook_end_rendering(void *cmd) {
    atomic_fetch_add_explicit(&prof_cur.rp_ends, 1, memory_order_relaxed);
    uint64_t drw = prof_tls_rp_draws;
    uint32_t bin = prof_tls_in_rp_bars;
    prof_tls_in_rp_bars = 0;
    prof_finish_tls_rp();
    if (atomic_load_explicit(&prof_detail, memory_order_relaxed) &&
        atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        uint64_t t0 = prof_now_ns();
        prof_real_end_rendering(cmd);
        uint64_t t1 = prof_now_ns();
        prof_mark_cmd_span(t1);
        atomic_fetch_add_explicit(&prof_cur.rp_ns, t1 - t0, memory_order_relaxed);
    } else {
        prof_real_end_rendering(cmd);
    }
    if (prof_tls_pass_slot > 0 && prof_tls_pass_cb == cmd) {
        uint32_t j = prof_tls_pass_slot - 1u;
        prof_tls_pass_slot = 0;
        prof_tls_pass_cb = NULL;
        uint64_t qp = __atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE);
        if (qp) {
            prof_vk_cmd_write_ts(cmd, 0x00002000u /* BOTTOM_OF_PIPE */, qp, 2u * j + 1u);
            ProfPassRec *rec = &prof_pass_recs[j];
            rec->draws = (uint32_t)drw;
            rec->bar_in = bin;
            rec->rec_done_ns = prof_now_ns();
            atomic_store_explicit(&rec->done, 1, memory_order_release);
        }
    }
}
static void prof_hook_begin_rp(void *cmd, const void *info, uint32_t contents) {
    atomic_fetch_add_explicit(&prof_cur.rp_begins, 1, memory_order_relaxed);
    prof_tls_rp_draws = 0;
    prof_tls_in_rp = 1;
    prof_real_begin_rp(cmd, info, contents);
}
static void prof_hook_end_rp(void *cmd) {
    atomic_fetch_add_explicit(&prof_cur.rp_ends, 1, memory_order_relaxed);
    prof_finish_tls_rp();
    prof_real_end_rp(cmd);
}
static inline uint64_t prof_fnv1a(const uint32_t *p, size_t nwords) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < nwords; ++i) h = (h ^ p[i]) * UINT64_C(1099511628211);
    return h ? h : 1u;
}

static void prof_sh_put(ProfShEntry *tab, uint64_t key, uint64_t h0, uint64_t h1, void *spv, uint32_t bytes) {
    if (!key) return;
    uint32_t idx = (uint32_t)(((key >> 4) ^ (key >> 17)) & (PROF_SH_TAB_SIZE - 1u));
    for (uint32_t i = 0; i < PROF_SH_TAB_SIZE; ++i) {
        ProfShEntry *e = &tab[(idx + i) & (PROF_SH_TAB_SIZE - 1u)];
        if (e->key == 0 || e->key == key) {
            e->key = key; e->h0 = h0; e->h1 = h1;
            if (spv) { e->spv = spv; e->spv_bytes = bytes; }
            return;
        }
    }
}

static int prof_sh_get(ProfShEntry *tab, uint64_t key, uint64_t *h0, uint64_t *h1) {
    if (!key) return 0;
    uint32_t idx = (uint32_t)(((key >> 4) ^ (key >> 17)) & (PROF_SH_TAB_SIZE - 1u));
    for (uint32_t i = 0; i < PROF_SH_TAB_SIZE; ++i) {
        ProfShEntry *e = &tab[(idx + i) & (PROF_SH_TAB_SIZE - 1u)];
        if (e->key == 0) return 0;
        if (e->key == key) { *h0 = e->h0; *h1 = e->h1; return 1; }
    }
    return 0;
}

static inline void prof_record_draw_shader(void *cmd) {
    if (prof_tls_pass_slot == 0 || prof_tls_pass_cb != cmd || !prof_tls_cur_gfx_pipe) return;
    uint64_t fs = 0, vs = 0;
    pthread_mutex_lock(&prof_sh_mu);
    prof_sh_get(prof_pipe_tab, prof_tls_cur_gfx_pipe, &fs, &vs);
    pthread_mutex_unlock(&prof_sh_mu);
    if (!fs && !vs) return;
    ProfPassRec *rec = &prof_pass_recs[prof_tls_pass_slot - 1u];
    for (int k = 0; k < 4; ++k) {
        if (rec->sh[k].draws == 0) {
            rec->sh[k].fs = fs; rec->sh[k].vs = vs; rec->sh[k].draws = 1u;
            return;
        }
        if (rec->sh[k].fs == fs && rec->sh[k].vs == vs) {
            rec->sh[k].draws++;
            return;
        }
    }
}

static void prof_hook_draw(void *cmd, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi) {
    atomic_fetch_add_explicit(&prof_cur.draws_dir, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    if (atomic_load_explicit(&prof_detail, memory_order_relaxed) &&
        atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        uint64_t t0 = prof_now_ns();
        prof_real_draw(cmd, vc, ic, fv, fi);
        atomic_fetch_add_explicit(&prof_cur.draw_ns, prof_now_ns() - t0, memory_order_relaxed);
        return;
    }
    prof_real_draw(cmd, vc, ic, fv, fi);
}
static void prof_hook_draw_indexed(void *cmd, uint32_t idxc, uint32_t ic, uint32_t fi, int32_t vo, uint32_t finst) {
    atomic_fetch_add_explicit(&prof_cur.draws_dir, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    if (atomic_load_explicit(&prof_detail, memory_order_relaxed) &&
        atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        uint64_t t0 = prof_now_ns();
        prof_real_draw_indexed(cmd, idxc, ic, fi, vo, finst);
        atomic_fetch_add_explicit(&prof_cur.draw_ns, prof_now_ns() - t0, memory_order_relaxed);
        return;
    }
    prof_real_draw_indexed(cmd, idxc, ic, fi, vo, finst);
}
static void prof_hook_draw_indirect(void *cmd, uint64_t buf, uint64_t off, uint32_t cnt, uint32_t st) {
    atomic_fetch_add_explicit(&prof_cur.draws_ind, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    prof_real_draw_indirect(cmd, buf, off, cnt, st);
}
static void prof_hook_draw_idx_indirect(void *cmd, uint64_t buf, uint64_t off, uint32_t cnt, uint32_t st) {
    atomic_fetch_add_explicit(&prof_cur.draws_ind, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    prof_real_draw_idx_indirect(cmd, buf, off, cnt, st);
}
static void prof_hook_draw_ind_count(void *cmd, uint64_t b, uint64_t o, uint64_t cb, uint64_t co, uint32_t mx, uint32_t st) {
    atomic_fetch_add_explicit(&prof_cur.draws_ind, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    prof_real_draw_ind_count(cmd, b, o, cb, co, mx, st);
}
static void prof_hook_draw_idx_ind_count(void *cmd, uint64_t b, uint64_t o, uint64_t cb, uint64_t co, uint32_t mx, uint32_t st) {
    atomic_fetch_add_explicit(&prof_cur.draws_ind, 1, memory_order_relaxed);
    if (prof_tls_in_rp) { prof_tls_rp_draws++; prof_record_draw_shader(cmd); }
    prof_real_draw_idx_ind_count(cmd, b, o, cb, co, mx, st);
}
static void prof_hook_dispatch(void *cmd, uint32_t x, uint32_t y, uint32_t z) {
    atomic_fetch_add_explicit(&prof_cur.dispatches, 1, memory_order_relaxed);
    if (__atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE) && atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        prof_tls_gap_dsp++;
    }
    if (atomic_load_explicit(&prof_detail, memory_order_relaxed) &&
        atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        uint64_t t0 = prof_now_ns();
        prof_real_dispatch(cmd, x, y, z);
        uint64_t t1 = prof_now_ns();
        prof_mark_cmd_span(t1);
        atomic_fetch_add_explicit(&prof_cur.dsp_ns, t1 - t0, memory_order_relaxed);
        return;
    }
    prof_real_dispatch(cmd, x, y, z);
}
static void prof_hook_dispatch_ind(void *cmd, uint64_t buf, uint64_t off) {
    atomic_fetch_add_explicit(&prof_cur.dispatches, 1, memory_order_relaxed);
    if (__atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE) && atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        prof_tls_gap_dsp++;
    }
    prof_real_dispatch_ind(cmd, buf, off);
}
static void prof_hook_barrier(void *cmd, uint32_t ss, uint32_t ds, uint32_t dep, uint32_t mc, const void *pm,
                              uint32_t bc_c, const void *pb, uint32_t ic, const void *pi) {
    if (atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&prof_cur.barriers, 1, memory_order_relaxed);
        if (prof_tls_in_rp) prof_tls_in_rp_bars++;
        else prof_tls_gap_bars++;
        if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
            if (prof_tls_in_rp) atomic_fetch_add_explicit(&prof_cur.bar_in_rp, 1, memory_order_relaxed);
            uint64_t t0 = prof_now_ns();
            prof_real_barrier(cmd, ss, ds, dep, mc, pm, bc_c, pb, ic, pi);
            atomic_fetch_add_explicit(&prof_cur.bar_ns, prof_now_ns() - t0, memory_order_relaxed);
            return;
        }
    }
    prof_real_barrier(cmd, ss, ds, dep, mc, pm, bc_c, pb, ic, pi);
}
static void prof_hook_barrier2(void *cmd, const void *dep_info) {
    if (atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&prof_cur.barriers, 1, memory_order_relaxed);
        if (prof_tls_in_rp) prof_tls_in_rp_bars++;
        else prof_tls_gap_bars++;
        if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
            if (prof_tls_in_rp) atomic_fetch_add_explicit(&prof_cur.bar_in_rp, 1, memory_order_relaxed);
            uint64_t t0 = prof_now_ns();
            prof_real_barrier2(cmd, dep_info);
            atomic_fetch_add_explicit(&prof_cur.bar_ns, prof_now_ns() - t0, memory_order_relaxed);
            return;
        }
    }
    prof_real_barrier2(cmd, dep_info);
}
static void prof_hook_copy_buf(void *cmd, uint64_t src, uint64_t dst, uint32_t count, const UmaVkBufferCopy *regions) {
    if (atomic_load_explicit(&prof_armed, memory_order_relaxed) && regions && count <= 1024u) {
        uint64_t tot = 0;
        for (uint32_t i = 0; i < count; ++i) tot += regions[i].size;
        atomic_fetch_add_explicit(&prof_cur.copy_buf_bytes, tot, memory_order_relaxed);
        prof_tls_gap_cpy_b += tot;
        if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
            uint64_t t0 = prof_now_ns();
            prof_real_copy_buf(cmd, src, dst, count, regions);
            atomic_fetch_add_explicit(&prof_cur.cpy_ns, prof_now_ns() - t0, memory_order_relaxed);
            return;
        }
    }
    prof_real_copy_buf(cmd, src, dst, count, regions);
}
static void prof_hook_copy_buf_img(void *cmd, uint64_t src, uint64_t dst, uint32_t lay, uint32_t count, const void *reg) {
    if (atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&prof_cur.copy_img_calls, 1, memory_order_relaxed);
        prof_tls_gap_cpy_img++;
        if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
            uint64_t t0 = prof_now_ns();
            prof_real_copy_buf_img(cmd, src, dst, lay, count, reg);
            atomic_fetch_add_explicit(&prof_cur.cpy_ns, prof_now_ns() - t0, memory_order_relaxed);
            return;
        }
    }
    prof_real_copy_buf_img(cmd, src, dst, lay, count, reg);
}

static _Atomic uint32_t prof_sub_inflight = 0;
static __thread uint64_t prof_tls_prev_u = 0, prof_tls_prev_s = 0, prof_tls_prev_sw = 0;
static __thread int prof_tls_ru_init = 0;

static int32_t prof_hook_queue_submit(void *q, uint32_t count, const ProfVkSubmitInfo *submits, uint64_t fence) {
    if (!atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        return prof_real_queue_submit(q, count, submits, fence);
    }
    atomic_fetch_add_explicit(&prof_sub_seq, 1u, memory_order_relaxed);
    uint64_t cbs = 0, wsems = 0, ssems = 0;
    if (submits) {
        for (uint32_t i = 0; i < count; ++i) {
            cbs   += submits[i].commandBufferCount;
            wsems += submits[i].waitSemaphoreCount;
            ssems += submits[i].signalSemaphoreCount;
        }
    }
    const char *tnm = prof_thread_name();
    int is_gc = prof_is_gpucomm_thread(tnm);
    uint32_t conc = atomic_fetch_add_explicit(&prof_sub_inflight, 1, memory_order_relaxed);
    uint64_t u0, s0, f0, nc0, u1, s1, f1, nc1;
    prof_rusage_thread(&u0, &s0, &f0, &nc0);
    if (is_gc && atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
        if (prof_tls_ru_init) {
            if (u0 >= prof_tls_prev_u) atomic_fetch_add_explicit(&prof_cur.gc_u_us, u0 - prof_tls_prev_u, memory_order_relaxed);
            if (s0 >= prof_tls_prev_s) atomic_fetch_add_explicit(&prof_cur.gc_s_us, s0 - prof_tls_prev_s, memory_order_relaxed);
            if (f0 >= prof_tls_prev_sw) atomic_fetch_add_explicit(&prof_cur.gc_sw, f0 - prof_tls_prev_sw, memory_order_relaxed);
        }
        prof_tls_ru_init = 1;
    }
    uint64_t t0 = prof_now_ns();
    int32_t rc = prof_real_queue_submit(q, count, submits, fence);
    uint64_t t1 = prof_now_ns();
    atomic_fetch_sub_explicit(&prof_sub_inflight, 1, memory_order_relaxed);
    prof_rusage_thread(&u1, &s1, &f1, &nc1);
    if (is_gc && atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
        prof_tls_prev_u = u1;
        prof_tls_prev_s = s1;
        prof_tls_prev_sw = f1;
        if (u1 >= u0) atomic_fetch_add_explicit(&prof_cur.gc_u_us, u1 - u0, memory_order_relaxed);
        if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.gc_s_us, s1 - s0, memory_order_relaxed);
        if (f1 >= f0) atomic_fetch_add_explicit(&prof_cur.gc_sw, f1 - f0, memory_order_relaxed);
    }
    uint64_t dt_ns = (t1 > t0) ? (t1 - t0) : 0;
    atomic_fetch_add_explicit(&prof_cur.submits, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.submit_cbs, cbs, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.submit_wsems, wsems, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.submit_ns, dt_ns, memory_order_relaxed);
    if (is_gc) {
        atomic_fetch_add_explicit(&prof_cur.submits_gpucomm, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&prof_cur.submit_gpucomm_ns, dt_ns, memory_order_relaxed);
    }
    if (u1 >= u0) atomic_fetch_add_explicit(&prof_cur.submit_user_us, u1 - u0, memory_order_relaxed);
    if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.submit_sys_us, s1 - s0, memory_order_relaxed);
    if (f1 >= f0) atomic_fetch_add_explicit(&prof_cur.submit_nvcsw, f1 - f0, memory_order_relaxed);
    if (dt_ns >= UINT64_C(5000000)) {
        uint64_t rem = atomic_load_explicit(&prof_call_log_budget, memory_order_relaxed);
        if (rem > 0 && atomic_fetch_sub_explicit(&prof_call_log_budget, 1, memory_order_relaxed) > 0) {
            uint64_t lf = atomic_load_explicit(&prof_last_flip_ns_atomic, memory_order_relaxed);
            double since_flip = (lf && t0 >= lf) ? (double)(t0 - lf) / 1e6 : -1.0;
            fprintf(stderr, "SOP prof_call sub thr=%s q=%p conc=%u ms=%.2f u=%.2f s=%.2f sw=%llu cnt=%u cb=%llu ws=%llu ss=%llu fen=%u t=%.1f\n",
                    tnm, q, conc, (double)dt_ns / 1e6,
                    u1 >= u0 ? (double)(u1 - u0) / 1e3 : 0.0,
                    s1 >= s0 ? (double)(s1 - s0) / 1e3 : 0.0,
                    (unsigned long long)(f1 >= f0 ? f1 - f0 : 0),
                    count, (unsigned long long)cbs, (unsigned long long)wsems, (unsigned long long)ssems,
                    fence ? 1u : 0u, since_flip);
        }
    }
    return rc;
}

static int32_t prof_hook_queue_submit2(void *q, uint32_t count, const void *submits, uint64_t fence) {
    if (!atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        return prof_real_queue_submit2(q, count, submits, fence);
    }
    const char *tnm = prof_thread_name();
    int is_gc = prof_is_gpucomm_thread(tnm);
    uint64_t u0, s0, f0, nc0, u1, s1, f1, nc1;
    prof_rusage_thread(&u0, &s0, &f0, &nc0);
    uint64_t t0 = prof_now_ns();
    int32_t rc = prof_real_queue_submit2(q, count, submits, fence);
    uint64_t t1 = prof_now_ns();
    prof_rusage_thread(&u1, &s1, &f1, &nc1);
    uint64_t dt_ns = (t1 > t0) ? (t1 - t0) : 0;
    atomic_fetch_add_explicit(&prof_cur.submits, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.submit_ns, dt_ns, memory_order_relaxed);
    if (is_gc) {
        atomic_fetch_add_explicit(&prof_cur.submits_gpucomm, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&prof_cur.submit_gpucomm_ns, dt_ns, memory_order_relaxed);
    }
    if (u1 >= u0) atomic_fetch_add_explicit(&prof_cur.submit_user_us, u1 - u0, memory_order_relaxed);
    if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.submit_sys_us, s1 - s0, memory_order_relaxed);
    if (f1 >= f0) atomic_fetch_add_explicit(&prof_cur.submit_nvcsw, f1 - f0, memory_order_relaxed);
    return rc;
}

static int32_t prof_hook_wait_sem(void *dev, const void *info, uint64_t timeout) {
    if (!atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        return prof_real_wait_sem(dev, info, timeout);
    }
    const char *tnm = prof_thread_name();
    int is_gc = prof_is_gpucomm_thread(tnm);
    const ProfVkSemaphoreWaitInfo *wi = (const ProfVkSemaphoreWaitInfo *)info;
    uint32_t scnt = wi ? wi->semaphoreCount : 0;
    uint64_t val0 = (wi && scnt > 0 && wi->pValues) ? wi->pValues[0] : 0;
    uint64_t u0, s0, f0, nc0, u1, s1, f1, nc1;
    prof_rusage_thread(&u0, &s0, &f0, &nc0);
    uint64_t t0 = prof_now_ns();
    int32_t rc = prof_real_wait_sem(dev, info, timeout);
    uint64_t t1 = prof_now_ns();
    prof_rusage_thread(&u1, &s1, &f1, &nc1);
    uint64_t dt_ns = (t1 > t0) ? (t1 - t0) : 0;
    atomic_fetch_add_explicit(&prof_cur.sem_waits, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.sem_wait_ns, dt_ns, memory_order_relaxed);
    if (is_gc) {
        atomic_fetch_add_explicit(&prof_cur.sem_wait_gpucomm, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&prof_cur.sem_wait_gpucomm_ns, dt_ns, memory_order_relaxed);
    }
    if (u1 >= u0) atomic_fetch_add_explicit(&prof_cur.sem_wait_user_us, u1 - u0, memory_order_relaxed);
    if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.sem_wait_sys_us, s1 - s0, memory_order_relaxed);
    if (f1 >= f0) atomic_fetch_add_explicit(&prof_cur.sem_wait_nvcsw, f1 - f0, memory_order_relaxed);
    if (dt_ns >= UINT64_C(5000000)) {
        uint64_t rem = atomic_load_explicit(&prof_call_log_budget, memory_order_relaxed);
        if (rem > 0 && atomic_fetch_sub_explicit(&prof_call_log_budget, 1, memory_order_relaxed) > 0) {
            uint64_t lf = atomic_load_explicit(&prof_last_flip_ns_atomic, memory_order_relaxed);
            double since_flip = (lf && t0 >= lf) ? (double)(t0 - lf) / 1e6 : -1.0;
            fprintf(stderr, "SOP prof_call wait_sem thr=%s ms=%.2f s=%.2f sw=%llu sems=%u val0=%llu t=%.1f\n",
                    tnm, (double)dt_ns / 1e6,
                    s1 >= s0 ? (double)(s1 - s0) / 1e3 : 0.0,
                    (unsigned long long)(f1 >= f0 ? f1 - f0 : 0),
                    scnt, (unsigned long long)val0, since_flip);
        }
    }
    return rc;
}

static int32_t prof_hook_wait_fences(void *dev, uint32_t count, const uint64_t *fences, uint32_t all, uint64_t timeout) {
    if (!atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        return prof_real_wait_fences(dev, count, fences, all, timeout);
    }
    uint64_t u0, s0, f0, nc0, u1, s1, f1, nc1;
    prof_rusage_thread(&u0, &s0, &f0, &nc0);
    uint64_t t0 = prof_now_ns();
    int32_t rc = prof_real_wait_fences(dev, count, fences, all, timeout);
    uint64_t t1 = prof_now_ns();
    prof_rusage_thread(&u1, &s1, &f1, &nc1);
    atomic_fetch_add_explicit(&prof_cur.fence_waits, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.fence_wait_ns, t1 - t0, memory_order_relaxed);
    if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.fence_wait_sys_us, s1 - s0, memory_order_relaxed);
    if (f1 >= f0) atomic_fetch_add_explicit(&prof_cur.sem_wait_nvcsw, f1 - f0, memory_order_relaxed);
    return rc;
}

static void prof_hook_cmd_bind_pipe(void *cmd, uint32_t bp, uint64_t pipe) {
    if (bp == 0u && pipe) prof_tls_cur_gfx_pipe = pipe;
    prof_real_cmd_bind_pipe(cmd, bp, pipe);
}

static int32_t prof_hook_create_shader_module(void *dev, const void *ci, const void *alloc, uint64_t *out) {
    int32_t rc = prof_real_create_shader_module(dev, ci, alloc, out);
    if (rc == 0 && ci && out && *out && atomic_load_explicit(&prof_pass_gpu_enabled, memory_order_relaxed)) {
        size_t code_sz = *(const size_t *)((const uint8_t *)ci + 24);
        const uint32_t *pcode = *(const uint32_t *const *)((const uint8_t *)ci + 32);
        if (pcode && code_sz >= 20u) {
            uint64_t h = prof_fnv1a(pcode, code_sz / 4u);
            void *spv_copy = NULL;
            if (atomic_load_explicit(&prof_dump_hot_spv, memory_order_relaxed) && code_sz <= (1u << 20)) {
                spv_copy = malloc(code_sz);
                if (spv_copy) memcpy(spv_copy, pcode, code_sz);
            }
            pthread_mutex_lock(&prof_sh_mu);
            prof_sh_put(prof_mod_tab, *out, h, 0, spv_copy, (uint32_t)code_sz);
            pthread_mutex_unlock(&prof_sh_mu);
        }
    }
    return rc;
}

static int32_t prof_hook_create_gfx_pipes(void *dev, uint64_t cache, uint32_t cnt, const void *infos, const void *alloc, uint64_t *out) {
    int armed = atomic_load_explicit(&prof_armed, memory_order_relaxed);
    uint64_t u0=0, s0=0, f0=0, nc0=0, t0=0;
    if (armed) { prof_rusage_thread(&u0, &s0, &f0, &nc0); t0 = prof_now_ns(); }
    int32_t rc = prof_real_create_gfx_pipes(dev, cache, cnt, infos, alloc, out);
    if (armed) {
        uint64_t t1 = prof_now_ns(), u1=0, s1=0, f1=0, nc1=0;
        prof_rusage_thread(&u1, &s1, &f1, &nc1);
        atomic_fetch_add_explicit(&prof_cur.pipe_creates, cnt, memory_order_relaxed);
        atomic_fetch_add_explicit(&prof_cur.pipe_ns, t1 - t0, memory_order_relaxed);
        if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.pipe_sys_us, s1 - s0, memory_order_relaxed);
    }
    if (rc == 0 && infos && out && atomic_load_explicit(&prof_pass_gpu_enabled, memory_order_relaxed)) {
        // sizeof(VkGraphicsPipelineCreateInfo) == 144? Compute stride cleanly from NDK or walk? Wait: check stride!
        const uint8_t *base = (const uint8_t *)infos;
        pthread_mutex_lock(&prof_sh_mu);
        for (uint32_t i = 0; i < cnt; ++i) {
            if (!out[i]) continue;
            const uint8_t *ci = base + (size_t)i * 144u; // VkGraphicsPipelineCreateInfo is 144B on LP64
            uint32_t sc = *(const uint32_t *)(ci + 20);
            const uint8_t *st = *(const uint8_t *const *)(ci + 24);
            uint64_t fs = 0, vs = 0;
            if (st && sc <= 8u) {
                for (uint32_t k = 0; k < sc; ++k) {
                    const uint8_t *sk = st + (size_t)k * 48u;
                    uint32_t sflag = *(const uint32_t *)(sk + 20);
                    uint64_t mod = *(const uint64_t *)(sk + 24);
                    uint64_t mh = 0, dummy = 0;
                    if (mod && prof_sh_get(prof_mod_tab, mod, &mh, &dummy)) {
                        if (sflag == 0x10u) fs = mh;
                        else if (sflag == 0x01u) vs = mh;
                    }
                }
            }
            prof_sh_put(prof_pipe_tab, out[i], fs, vs, NULL, 0);
        }
        pthread_mutex_unlock(&prof_sh_mu);
    }
    return rc;
}

static int32_t prof_hook_create_comp_pipes(void *dev, uint64_t cache, uint32_t cnt, const void *infos, const void *alloc, uint64_t *out) {
    if (!atomic_load_explicit(&prof_armed, memory_order_relaxed)) {
        return prof_real_create_comp_pipes(dev, cache, cnt, infos, alloc, out);
    }
    uint64_t u0, s0, f0, nc0, u1, s1, f1, nc1;
    prof_rusage_thread(&u0, &s0, &f0, &nc0);
    uint64_t t0 = prof_now_ns();
    int32_t rc = prof_real_create_comp_pipes(dev, cache, cnt, infos, alloc, out);
    uint64_t t1 = prof_now_ns();
    prof_rusage_thread(&u1, &s1, &f1, &nc1);
    atomic_fetch_add_explicit(&prof_cur.pipe_creates, cnt, memory_order_relaxed);
    atomic_fetch_add_explicit(&prof_cur.pipe_ns, t1 - t0, memory_order_relaxed);
    if (s1 >= s0) atomic_fetch_add_explicit(&prof_cur.pipe_sys_us, s1 - s0, memory_order_relaxed);
    return rc;
}

static uint32_t prof_install_disp_hooks(void *dev, void *phys, void **disp, void *(*get_proc)(void *, const char *), uint32_t hooked_mask) {
    if (!atomic_load_explicit(&prof_enabled, memory_order_relaxed)) return 0;
    prof_pass_init_gpu(dev, phys, disp, get_proc);
    uint32_t m = 0;

    if (disp[0x630 / 8]) {
        void *orig_beg = disp[0x630 / 8];
        prof_real_begin_rendering = (void (*)(void*, const void*))orig_beg;
        __atomic_store_n(&disp[0x630 / 8], (void *)prof_hook_begin_rendering, __ATOMIC_RELEASE);
        if (disp[0x980 / 8] == orig_beg) __atomic_store_n(&disp[0x980 / 8], (void *)prof_hook_begin_rendering, __ATOMIC_RELEASE);
        m |= 1u << 0;
    }
    if (disp[0x638 / 8]) {
        void *orig_end = disp[0x638 / 8];
        prof_real_end_rendering = (void (*)(void*))orig_end;
        __atomic_store_n(&disp[0x638 / 8], (void *)prof_hook_end_rendering, __ATOMIC_RELEASE);
        if (disp[0x988 / 8] == orig_end) __atomic_store_n(&disp[0x988 / 8], (void *)prof_hook_end_rendering, __ATOMIC_RELEASE);
        m |= 1u << 1;
    }

    void *p_beg_rp = get_proc(dev, "vkCmdBeginRenderPass");
    void *p_end_rp = get_proc(dev, "vkCmdEndRenderPass");
    if (p_beg_rp && disp[0x430 / 8] == p_beg_rp) {
        prof_real_begin_rp = (void (*)(void*, const void*, uint32_t))p_beg_rp;
        __atomic_store_n(&disp[0x430 / 8], (void *)prof_hook_begin_rp, __ATOMIC_RELEASE);
    }
    if (p_end_rp && disp[0x440 / 8] == p_end_rp) {
        prof_real_end_rp = (void (*)(void*))p_end_rp;
        __atomic_store_n(&disp[0x440 / 8], (void *)prof_hook_end_rp, __ATOMIC_RELEASE);
    }

    void *p_drw = get_proc(dev, "vkCmdDraw");
    void *p_drwi = get_proc(dev, "vkCmdDrawIndexed");
    void *p_ind = get_proc(dev, "vkCmdDrawIndirect");
    void *p_indi = get_proc(dev, "vkCmdDrawIndexedIndirect");
    void *p_indc = get_proc(dev, "vkCmdDrawIndirectCountKHR");
    void *p_indic = get_proc(dev, "vkCmdDrawIndexedIndirectCountKHR");
    if (p_drw && disp[0x3f0 / 8] == p_drw) {
        prof_real_draw = (void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t))p_drw;
        __atomic_store_n(&disp[0x3f0 / 8], (void *)prof_hook_draw, __ATOMIC_RELEASE);
        m |= 1u << 2;
    }
    if (p_drwi && disp[0x3f8 / 8] == p_drwi) {
        prof_real_draw_indexed = (void (*)(void*, uint32_t, uint32_t, uint32_t, int32_t, uint32_t))p_drwi;
        __atomic_store_n(&disp[0x3f8 / 8], (void *)prof_hook_draw_indexed, __ATOMIC_RELEASE);
        m |= 1u << 3;
    }
    if (p_ind && disp[0x400 / 8] == p_ind) {
        prof_real_draw_indirect = (void (*)(void*, uint64_t, uint64_t, uint32_t, uint32_t))p_ind;
        __atomic_store_n(&disp[0x400 / 8], (void *)prof_hook_draw_indirect, __ATOMIC_RELEASE);
    }
    if (p_indi && disp[0x408 / 8] == p_indi) {
        prof_real_draw_idx_indirect = (void (*)(void*, uint64_t, uint64_t, uint32_t, uint32_t))p_indi;
        __atomic_store_n(&disp[0x408 / 8], (void *)prof_hook_draw_idx_indirect, __ATOMIC_RELEASE);
    }
    if (p_indc && disp[0x560 / 8] == p_indc) {
        prof_real_draw_ind_count = (void (*)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, uint32_t))p_indc;
        __atomic_store_n(&disp[0x560 / 8], (void *)prof_hook_draw_ind_count, __ATOMIC_RELEASE);
        if (disp[0xeb8 / 8] == p_indc) __atomic_store_n(&disp[0xeb8 / 8], (void *)prof_hook_draw_ind_count, __ATOMIC_RELEASE);
    }
    if (p_indic && disp[0x568 / 8] == p_indic) {
        prof_real_draw_idx_ind_count = (void (*)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, uint32_t))p_indic;
        __atomic_store_n(&disp[0x568 / 8], (void *)prof_hook_draw_idx_ind_count, __ATOMIC_RELEASE);
        if (disp[0xec0 / 8] == p_indic) __atomic_store_n(&disp[0xec0 / 8], (void *)prof_hook_draw_idx_ind_count, __ATOMIC_RELEASE);
    }

    void *p_dsp = get_proc(dev, "vkCmdDispatch");
    void *p_dspi = get_proc(dev, "vkCmdDispatchIndirect");
    if (p_dsp && disp[0x338 / 8] == p_dsp) {
        prof_real_dispatch = (void (*)(void*, uint32_t, uint32_t, uint32_t))p_dsp;
        __atomic_store_n(&disp[0x338 / 8], (void *)prof_hook_dispatch, __ATOMIC_RELEASE);
        m |= 1u << 4;
    }
    if (p_dspi && disp[0x340 / 8] == p_dspi) {
        prof_real_dispatch_ind = (void (*)(void*, uint64_t, uint64_t))p_dspi;
        __atomic_store_n(&disp[0x340 / 8], (void *)prof_hook_dispatch_ind, __ATOMIC_RELEASE);
    }

    // Chain cleanly with UMA hooks when UMA owns disp[slot]
    void *p_bar = get_proc(dev, "vkCmdPipelineBarrier");
    if (p_bar) {
        if ((hooked_mask & 1u) && real_vk_cmd_barrier == p_bar) {
            prof_real_barrier = real_vk_cmd_barrier;
            real_vk_cmd_barrier = prof_hook_barrier;
            m |= 1u << 5;
        } else if (disp[0x210 / 8] == p_bar) {
            prof_real_barrier = (void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t, const void*, uint32_t, const void*, uint32_t, const void*))p_bar;
            __atomic_store_n(&disp[0x210 / 8], (void *)prof_hook_barrier, __ATOMIC_RELEASE);
            m |= 1u << 5;
        }
    }
    void *p_bar2 = get_proc(dev, "vkCmdPipelineBarrier2");
    if (p_bar2) {
        if ((hooked_mask & 2u) && real_vk_cmd_barrier2 == p_bar2) {
            prof_real_barrier2 = real_vk_cmd_barrier2;
            real_vk_cmd_barrier2 = prof_hook_barrier2;
            m |= 1u << 6;
        } else if (disp[0x5b8 / 8] == p_bar2) {
            prof_real_barrier2 = (void (*)(void*, const void*))p_bar2;
            __atomic_store_n(&disp[0x5b8 / 8], (void *)prof_hook_barrier2, __ATOMIC_RELEASE);
            m |= 1u << 6;
        }
    }
    void *p_copy = get_proc(dev, "vkCmdCopyBuffer");
    if (p_copy) {
        if ((hooked_mask & 1u) && real_vk_cmd_copy_buf == p_copy) {
            prof_real_copy_buf = real_vk_cmd_copy_buf;
            real_vk_cmd_copy_buf = prof_hook_copy_buf;
        } else if (disp[0x1e0 / 8] == p_copy) {
            prof_real_copy_buf = (void (*)(void*, uint64_t, uint64_t, uint32_t, const UmaVkBufferCopy*))p_copy;
            __atomic_store_n(&disp[0x1e0 / 8], (void *)prof_hook_copy_buf, __ATOMIC_RELEASE);
        }
    }
    void *p_cpyi = get_proc(dev, "vkCmdCopyBufferToImage");
    if (p_cpyi && disp[0x1f0 / 8] == p_cpyi) {
        prof_real_copy_buf_img = (void (*)(void*, uint64_t, uint64_t, uint32_t, uint32_t, const void*))p_cpyi;
        __atomic_store_n(&disp[0x1f0 / 8], (void *)prof_hook_copy_buf_img, __ATOMIC_RELEASE);
    }

    void *p_sub = get_proc(dev, "vkQueueSubmit");
    if (p_sub) {
        if ((hooked_mask & 1u) && real_vk_queue_submit == p_sub) {
            prof_real_queue_submit = (int32_t (*)(void*, uint32_t, const ProfVkSubmitInfo*, uint64_t))real_vk_queue_submit;
            real_vk_queue_submit = (int32_t (*)(void*, uint32_t, const void*, uint64_t))prof_hook_queue_submit;
            m |= 1u << 7;
        } else if (disp[0x90 / 8] == p_sub) {
            prof_real_queue_submit = (int32_t (*)(void*, uint32_t, const ProfVkSubmitInfo*, uint64_t))p_sub;
            __atomic_store_n(&disp[0x90 / 8], (void *)prof_hook_queue_submit, __ATOMIC_RELEASE);
            m |= 1u << 7;
        }
    }
    void *p_sub2 = get_proc(dev, "vkQueueSubmit2");
    if (p_sub2) {
        if ((hooked_mask & 4u) && real_vk_queue_submit2 == p_sub2) {
            prof_real_queue_submit2 = real_vk_queue_submit2;
            real_vk_queue_submit2 = prof_hook_queue_submit2;
        } else if (disp[0x5c8 / 8] == p_sub2) {
            prof_real_queue_submit2 = (int32_t (*)(void*, uint32_t, const void*, uint64_t))p_sub2;
            __atomic_store_n(&disp[0x5c8 / 8], (void *)prof_hook_queue_submit2, __ATOMIC_RELEASE);
        }
    }

    if (disp[0x538 / 8]) {
        void *orig_ws = disp[0x538 / 8];
        prof_real_wait_sem = (int32_t (*)(void*, const void*, uint64_t))orig_ws;
        __atomic_store_n(&disp[0x538 / 8], (void *)prof_hook_wait_sem, __ATOMIC_RELEASE);
        if (disp[0xf38 / 8] == orig_ws) __atomic_store_n(&disp[0xf38 / 8], (void *)prof_hook_wait_sem, __ATOMIC_RELEASE);
        m |= 1u << 8;
    }
    void *p_wait_fen = get_proc(dev, "vkWaitForFences");
    if (p_wait_fen) {
        if ((hooked_mask & 1u) && real_vk_wait_fences == p_wait_fen) {
            prof_real_wait_fences = real_vk_wait_fences;
            real_vk_wait_fences = prof_hook_wait_fences;
        } else if (disp[0x138 / 8] == p_wait_fen) {
            prof_real_wait_fences = (int32_t (*)(void*, uint32_t, const uint64_t*, uint32_t, uint64_t))p_wait_fen;
            __atomic_store_n(&disp[0x138 / 8], (void *)prof_hook_wait_fences, __ATOMIC_RELEASE);
        }
    }

    void *p_cgfx = get_proc(dev, "vkCreateGraphicsPipelines");
    void *p_ccmp = get_proc(dev, "vkCreateComputePipelines");
    if (p_cgfx && disp[0x368 / 8] == p_cgfx) {
        prof_real_create_gfx_pipes = (int32_t (*)(void*, uint64_t, uint32_t, const void*, const void*, uint64_t*))p_cgfx;
        __atomic_store_n(&disp[0x368 / 8], (void *)prof_hook_create_gfx_pipes, __ATOMIC_RELEASE);
        m |= 1u << 9;
    }
    if (p_ccmp && disp[0x2b0 / 8] == p_ccmp) {
        prof_real_create_comp_pipes = (int32_t (*)(void*, uint64_t, uint32_t, const void*, const void*, uint64_t*))p_ccmp;
        __atomic_store_n(&disp[0x2b0 / 8], (void *)prof_hook_create_comp_pipes, __ATOMIC_RELEASE);
        m |= 1u << 10;
    }
    if (atomic_load_explicit(&prof_pass_gpu_enabled, memory_order_relaxed)) {
        void *p_csm = get_proc(dev, "vkCreateShaderModule");
        if (p_csm) {
            for (size_t s = 0; s < 512u; ++s) {
                if (disp[s] == p_csm) {
                    prof_real_create_shader_module = (int32_t (*)(void*, const void*, const void*, uint64_t*))p_csm;
                    __atomic_store_n(&disp[s], (void *)prof_hook_create_shader_module, __ATOMIC_RELEASE);
                    m |= 1u << 11;
                    break;
                }
            }
        }
        void *p_bp = get_proc(dev, "vkCmdBindPipeline");
        if (p_bp) {
            if (disp[0x320 / 8] == p_bp) {
                prof_real_cmd_bind_pipe = (void (*)(void*, uint32_t, uint64_t))p_bp;
                __atomic_store_n(&disp[0x320 / 8], (void *)prof_hook_cmd_bind_pipe, __ATOMIC_RELEASE);
                m |= 1u << 12;
            } else if (disp[0x320 / 8] == (void *)hook_vk_cmd_bind_pipe) {
                m |= 1u << 12;
            }
        }
    }
    return m;
}

static void prof_atexit_dump(void) {
    prof_dump_summary("exit");
}

static void init_post_arena_prof(void) {
    real_on_flip = (void (*)(uint64_t))dlsym(RTLD_NEXT, S(SYM_ON_FLIP));
    const char *e = getenv("SOP_POST_ARENA_PROF");
    if (e && !strcmp(e, "1") && real_on_flip) {
        const char *th = getenv("SOP_PROF_ARM_DRAWS");
        if (th && *th) {
            uint64_t v = strtoull(th, NULL, 10);
            if (v >= 50u && v <= 10000u) prof_arm_draws = v;
        }
        const char *dt = getenv("SOP_PROF_DETAIL");
        if (dt && !strcmp(dt, "1")) atomic_store_explicit(&prof_detail, 1, memory_order_relaxed);
        const char *pg = getenv("SOP_PASS_GPU_PROF");
        if (pg && !strcmp(pg, "1")) atomic_store_explicit(&prof_pass_gpu_enabled, 1, memory_order_relaxed);
        const char *dh = getenv("SOP_DUMP_HOT_SPV");
        if (dh && !strcmp(dh, "1")) atomic_store_explicit(&prof_dump_hot_spv, 1, memory_order_relaxed);
        atomic_store_explicit(&prof_enabled, 1, memory_order_relaxed);
        atexit(prof_atexit_dump);
        fprintf(stderr, "SOP post_arena_prof: enabled (arm_draws>=%llu detail=%d pass_gpu=%d)\n",
                (unsigned long long)prof_arm_draws,
                atomic_load_explicit(&prof_detail, memory_order_relaxed),
                atomic_load_explicit(&prof_pass_gpu_enabled, memory_order_relaxed));
    }
}

__attribute__((visibility("default"))) void SYM_ON_FLIP(uint64_t idx) {
    if (atomic_load_explicit(&prof_enabled, memory_order_relaxed)) {
        uint64_t now = prof_now_ns();
        uint64_t drw_dir = atomic_exchange_explicit(&prof_cur.draws_dir, 0, memory_order_relaxed);
        uint64_t drw_ind = atomic_exchange_explicit(&prof_cur.draws_ind, 0, memory_order_relaxed);
        uint64_t tot_drw = drw_dir + drw_ind;
        int armed = atomic_load_explicit(&prof_armed, memory_order_relaxed);
        if (armed) {
            ProfFrameSample s;
            memset(&s, 0, sizeof(s));
            s.rp          = atomic_exchange_explicit(&prof_cur.rp_begins, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.rp_ends, 0, memory_order_relaxed);
            s.rp_zero     = atomic_exchange_explicit(&prof_cur.rp_zero, 0, memory_order_relaxed);
            s.rp_one      = atomic_exchange_explicit(&prof_cur.rp_one, 0, memory_order_relaxed);
            s.rp_small    = atomic_exchange_explicit(&prof_cur.rp_small, 0, memory_order_relaxed);
            s.rp_multi    = atomic_exchange_explicit(&prof_cur.rp_multi, 0, memory_order_relaxed);
            s.drw_dir     = drw_dir;
            s.drw_ind     = drw_ind;
            s.dsp         = atomic_exchange_explicit(&prof_cur.dispatches, 0, memory_order_relaxed);
            s.bar         = atomic_exchange_explicit(&prof_cur.barriers, 0, memory_order_relaxed);
            s.subs        = atomic_exchange_explicit(&prof_cur.submits, 0, memory_order_relaxed);
            s.subs_gpucomm = atomic_exchange_explicit(&prof_cur.submits_gpucomm, 0, memory_order_relaxed);
            s.cbs         = atomic_exchange_explicit(&prof_cur.submit_cbs, 0, memory_order_relaxed);
            s.wsems       = atomic_exchange_explicit(&prof_cur.submit_wsems, 0, memory_order_relaxed);
            s.sub_ns      = atomic_exchange_explicit(&prof_cur.submit_ns, 0, memory_order_relaxed);
            s.sub_gpucomm_ns = atomic_exchange_explicit(&prof_cur.submit_gpucomm_ns, 0, memory_order_relaxed);
            s.sub_user_us = atomic_exchange_explicit(&prof_cur.submit_user_us, 0, memory_order_relaxed);
            s.sub_sys_us  = atomic_exchange_explicit(&prof_cur.submit_sys_us, 0, memory_order_relaxed);
            s.sub_nvcsw   = atomic_exchange_explicit(&prof_cur.submit_nvcsw, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.submit_nivcsw, 0, memory_order_relaxed);
            s.sem_waits   = atomic_exchange_explicit(&prof_cur.sem_waits, 0, memory_order_relaxed);
            s.sem_wait_gpucomm = atomic_exchange_explicit(&prof_cur.sem_wait_gpucomm, 0, memory_order_relaxed);
            uint64_t w_ns = atomic_exchange_explicit(&prof_cur.sem_wait_ns, 0, memory_order_relaxed);
            s.wait_gpucomm_ns = atomic_exchange_explicit(&prof_cur.sem_wait_gpucomm_ns, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.sem_wait_user_us, 0, memory_order_relaxed);
            uint64_t w_su = atomic_exchange_explicit(&prof_cur.sem_wait_sys_us, 0, memory_order_relaxed);
            uint64_t w_sw = atomic_exchange_explicit(&prof_cur.sem_wait_nvcsw, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.fence_waits, 0, memory_order_relaxed);
            w_ns         += atomic_exchange_explicit(&prof_cur.fence_wait_ns, 0, memory_order_relaxed);
            w_su         += atomic_exchange_explicit(&prof_cur.fence_wait_sys_us, 0, memory_order_relaxed);
            s.wait_ns     = w_ns;
            s.wait_sys_us = w_su;
            s.wait_nvcsw  = w_sw;
            s.pipe_cnt    = atomic_exchange_explicit(&prof_cur.pipe_creates, 0, memory_order_relaxed);
            s.pipe_ns     = atomic_exchange_explicit(&prof_cur.pipe_ns, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.pipe_sys_us, 0, memory_order_relaxed);
            s.copy_bytes  = atomic_exchange_explicit(&prof_cur.copy_buf_bytes, 0, memory_order_relaxed);
            s.copy_imgs   = atomic_exchange_explicit(&prof_cur.copy_img_calls, 0, memory_order_relaxed);
            s.draw_ns     = atomic_exchange_explicit(&prof_cur.draw_ns, 0, memory_order_relaxed);
            s.dsp_ns      = atomic_exchange_explicit(&prof_cur.dsp_ns, 0, memory_order_relaxed);
            s.rp_ns       = atomic_exchange_explicit(&prof_cur.rp_ns, 0, memory_order_relaxed);
            s.bar_ns      = atomic_exchange_explicit(&prof_cur.bar_ns, 0, memory_order_relaxed);
            s.cpy_ns      = atomic_exchange_explicit(&prof_cur.cpy_ns, 0, memory_order_relaxed);
            s.rp_same_fb  = atomic_exchange_explicit(&prof_cur.rp_same_fb, 0, memory_order_relaxed);
            s.rp_col_load = atomic_exchange_explicit(&prof_cur.rp_col_load, 0, memory_order_relaxed);
            s.rp_col_store = atomic_exchange_explicit(&prof_cur.rp_col_store, 0, memory_order_relaxed);
            s.rp_dep_load = atomic_exchange_explicit(&prof_cur.rp_dep_load, 0, memory_order_relaxed);
            s.rp_dep_store = atomic_exchange_explicit(&prof_cur.rp_dep_store, 0, memory_order_relaxed);
            s.bar_in_rp   = atomic_exchange_explicit(&prof_cur.bar_in_rp, 0, memory_order_relaxed);
            s.gc_u_us     = atomic_exchange_explicit(&prof_cur.gc_u_us, 0, memory_order_relaxed);
            s.gc_s_us     = atomic_exchange_explicit(&prof_cur.gc_s_us, 0, memory_order_relaxed);
            s.gc_sw       = atomic_exchange_explicit(&prof_cur.gc_sw, 0, memory_order_relaxed);
            if (atomic_load_explicit(&prof_detail, memory_order_relaxed)) {
                uint64_t fu, fs, fsw, fnisw;
                prof_rusage_thread(&fu, &fs, &fsw, &fnisw);
                if (prof_tls_ru_init) {
                    if (fu >= prof_tls_prev_u) s.fl_u_us = fu - prof_tls_prev_u;
                    if (fs >= prof_tls_prev_s) s.fl_s_us = fs - prof_tls_prev_s;
                    if (fsw >= prof_tls_prev_sw) s.fl_sw = fsw - prof_tls_prev_sw;
                }
                prof_tls_ru_init = 1;
                prof_tls_prev_u = fu;
                prof_tls_prev_s = fs;
                prof_tls_prev_sw = fsw;
            }
            uint64_t fc_ns = atomic_exchange_explicit(&prof_first_cmd_ns_atomic, 0, memory_order_relaxed);
            uint64_t lc_ns = atomic_exchange_explicit(&prof_last_cmd_ns_atomic, 0, memory_order_relaxed);

            int do_periodic = 0;
            pthread_mutex_lock(&prof_flip_mu);
            prof_total_flips++;
            uint64_t prev = prof_last_flip_ns;
            prof_last_flip_ns = now;
            atomic_store_explicit(&prof_last_flip_ns_atomic, now, memory_order_relaxed);
            uint64_t cur_af = prof_armed_frames;
            if (prev && now > prev) {
                s.dt_ms = (double)(now - prev) / 1e6;
                s.frame = prof_total_flips;
                if (fc_ns >= prev && fc_ns <= now) s.t_first_cmd_ms = (double)(fc_ns - prev) / 1e6;
                if (lc_ns >= prev && lc_ns <= now) s.t_last_cmd_ms  = (double)(lc_ns - prev) / 1e6;
                if (s.dt_ms < 2000.0) {
                    prof_record_frame(&s);
                    prof_armed_frames++;
                    cur_af = prof_armed_frames;
                    if ((prof_armed_frames % 50u) == 0u) do_periodic = 1;
                }
            }
            pthread_mutex_unlock(&prof_flip_mu);
            if (__atomic_load_n(&prof_pass_qpool, __ATOMIC_ACQUIRE) != 0) {
                uint32_t trig = atomic_load_explicit(&prof_pass_win_triggered, memory_order_relaxed);
                int open_win = -1;
                if (!(trig & 1u) && cur_af >= 10u) open_win = 0;
                else if (!(trig & 2u) && cur_af >= 40u) open_win = 1;
                else if (!(trig & 4u) && cur_af >= 80u) open_win = 2;
                else if (!(trig & 8u) && ((cur_af >= 110u && s.dsp >= 300u) || cur_af >= 150u)) open_win = 3;
                if (open_win >= 0 && atomic_load_explicit(&prof_pass_win_rem, memory_order_relaxed) <= 0) {
                    atomic_fetch_or_explicit(&prof_pass_win_triggered, 1u << (unsigned)open_win, memory_order_relaxed);
                    atomic_store_explicit(&prof_pass_cur_win, (uint32_t)open_win, memory_order_relaxed);
                    atomic_store_explicit(&prof_pass_win_rp_seq, 0u, memory_order_relaxed);
                    atomic_store_explicit(&prof_pass_win_rem, (int32_t)PROF_PASS_WIN_BUDGET, memory_order_release);
                    fprintf(stderr, "SOP pass_win_start w=%d af=%llu prev_dsp=%llu prev_dt=%.2fms\n",
                            open_win, (unsigned long long)cur_af, (unsigned long long)s.dsp, s.dt_ms);
                }
                prof_pass_harvest(0);
            }
            if (do_periodic) prof_dump_summary("mid");
        } else {
            pthread_mutex_lock(&prof_flip_mu);
            prof_total_flips++;
            uint64_t prev = prof_last_flip_ns;
            prof_last_flip_ns = now;
            atomic_store_explicit(&prof_last_flip_ns_atomic, now, memory_order_relaxed);
            uint64_t fno = prof_total_flips;
            pthread_mutex_unlock(&prof_flip_mu);
            (void)atomic_exchange_explicit(&prof_cur.rp_begins, 0, memory_order_relaxed);
            (void)atomic_exchange_explicit(&prof_cur.dispatches, 0, memory_order_relaxed);
            if (tot_drw >= prof_arm_draws) {
                atomic_store_explicit(&prof_armed, 1, memory_order_relaxed);
                double dt = (prev && now > prev) ? (double)(now - prev) / 1e6 : 0.0;
                fprintf(stderr, "SOP prof_armed: frame=%llu flip=%.2fms draws=%llu\n",
                        (unsigned long long)fno, dt, (unsigned long long)tot_drw);
            }
        }
    }
    if (real_on_flip) real_on_flip(idx);
}
