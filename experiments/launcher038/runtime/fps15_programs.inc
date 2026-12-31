// Generalized SOP v1.00 shader & fetch-shader backing mirror (fps6).
// Eliminates readback faults when GPU-written 4 KiB pages share memory with
// graphics shaders (PS/VS/GS/HS/ES/LS), compute shaders (CS), or GCN fetch shaders.
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <sys/mman.h>
#include <dlfcn.h>
#include <unistd.h>

#define SYM_REFRESH_GFX  _ZN6Vulkan13PipelineCache21RefreshGraphicsStagesERNS_17PipelineSelectionE
#define SYM_TRY_PREPARED _ZN6Vulkan13PipelineCache19TryPreparedPipelineERKNS_12PreparedDrawE
#define SYM_REFRESH_CS   _ZN6Vulkan13PipelineCache17RefreshComputeKeyEv
#define SYM_FETCH_DEC    _ZN6Shader3Gcn18FetchShaderDecodesEPKj
#define SYM_TRACE_BIND   _ZN9VideoCore11BufferCache12TraceBindingEmmbi
#define SYM_NOTE_GPU     _ZN9VideoCore11BufferCache12NoteGpuWriteEmm
#define SYM_NOTE_LGPU    _ZN9VideoCore11BufferCache17NoteLargeGpuWriteEmm
#define SYM_READ_MEM     _ZN9VideoCore11BufferCache10ReadMemoryEmmbb
#define SYM_DOWNLOAD_MEM _ZN9VideoCore11BufferCache14DownloadMemoryEPKNS_6BufferEmm
#define SYM_ENSURE_RES   _ZN9VideoCore11BufferCache14EnsureResidentEPKNS_6BufferEmmb
#define SYM_RT_COPY_BUF  _ZN6Vulkan7Runtime10CopyBufferEPKN9VideoCore6BufferES4_NSt6__ndk14spanIKN2vk10BufferCopyELm18446744073709551615EEE
#define SYM_SCHED_FINISH _ZN6Vulkan9Scheduler6FinishEv
#define SYM_VMA_INVAL    _ZN14VmaAllocator_T27FlushOrInvalidateAllocationEP15VmaAllocation_Tmm19VMA_CACHE_OPERATION
#define SYM_GET_SAMPLER  _ZN9VideoCore12TextureCache10GetSamplerERKN6AmdGpu7SamplerENS1_17BorderColorBufferEbf
#define SYM_RUN_SRT      _ZN6Shader13RunSrtProgramEPKjS1_Pj

#define Q(x) #x
#define S(x) Q(x)

static int   (*real_refresh_gfx)(void*, void*);
static void *(*real_try_prepared)(void*, const void*);
static int   (*real_refresh_cs)(void*);
static int   (*real_fetch_dec)(const void*);
static void  (*real_trace_bind)(void*, uintptr_t, size_t, bool, int);
static void  (*real_note_gpu)(void*, uintptr_t, size_t);
static void  (*real_note_lgpu)(void*, uintptr_t, size_t);
static void  (*real_read_mem)(void*, uintptr_t, size_t, bool, bool);
static void  (*real_download_mem)(void*, const void*, uint64_t, uint64_t);
static void  (*real_ensure_res)(void*, const void*, uint64_t, uint64_t, bool);
static void  (*real_rt_copy_buf)(void*, const void*, const void*, const void*, size_t);
static void  (*real_sched_finish)(void*);
static int32_t (*real_vma_inval)(void*, void*, uint64_t, uint64_t, int);
static uint64_t (*real_get_sampler)(void*, const void*, uint64_t, uint32_t, float);
static void (*real_run_srt)(const uint32_t*, const uint32_t*, uint32_t*);
static _Atomic int try_prepared_mirror_enabled = 1;

extern int  runtime_memory_direct_phys(uintptr_t, uint64_t*, uintptr_t*);
extern void runtime_memory_read_backing(uintptr_t, void*, uint64_t);
extern int  orig_runtime_memory_write_backing(uintptr_t, const void*, uint64_t);

// 1 bit per 4 KiB page below 128 GiB (2^37 -> 2^25 bits -> 4 MiB virtual MAP_NORESERVE).
#define GPU_BIT_LIMIT (UINT64_C(1) << 37)
static _Atomic(uint64_t) *gpu_page_bits;
// Coarse 2 MiB summary bitmap (2^37 / 2^21 = 65536 bits = 8 KiB, fits in L1D).
#define GPU_CHUNK_WORDS 1024u
static _Atomic(uint64_t) gpu_chunk_bits[GPU_CHUNK_WORDS];

static _Atomic int mirrors_stopped;
static _Thread_local int tl_in_prog_check;

// Persistent mirror cache: immutable once inserted so decoders retain valid pointers.
#define MIRROR_SLOTS 32768u
#define MIRROR_MASK  (MIRROR_SLOTS - 1u)
typedef struct {
    uintptr_t guest;
    uint64_t  hash;
    uint32_t  size;
    uint8_t   kind; // 1 = OrbShdr, 2 = FetchShader
    uint8_t  *view; // aligned(256), VA < 48 bits
} MirrorEntry;

static MirrorEntry mirror_table[MIRROR_SLOTS];
static pthread_mutex_t mirror_mu = PTHREAD_MUTEX_INITIALIZER;

// Bump arena for mirror allocations (256-byte aligned, allocated in 4 MiB slabs).
#define SLAB_SIZE (4u * 1024u * 1024u)
static uint8_t *slab_cur;
static size_t   slab_off;

static uint8_t *alloc_mirror_bytes(size_t sz) {
    size_t aligned = (sz + 255u) & ~(size_t)255u;
    if (aligned > SLAB_SIZE) return NULL;
    if (!slab_cur || slab_off + aligned > SLAB_SIZE) {
        void *p = mmap(NULL, SLAB_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return NULL;
        if (((uintptr_t)p >> 48) != 0) {
            munmap(p, SLAB_SIZE);
            return NULL;
        }
        slab_cur = (uint8_t *)p;
        slab_off = 0;
    }
    uint8_t *res = slab_cur + slab_off;
    slab_off += aligned;
    return res;
}

static inline void mark_gpu_pages(uintptr_t addr, size_t size) {
    if (!gpu_page_bits || !size || addr >= GPU_BIT_LIMIT) return;
    uintptr_t end = addr + size;
    if (end < addr || end > GPU_BIT_LIMIT) end = GPU_BIT_LIMIT;
    uint64_t first = addr >> 12;
    uint64_t last  = (end - 1u) >> 12;
    for (uint64_t w = first >> 6; w <= (last >> 6); ++w) {
        uint64_t lo = (w == (first >> 6)) ? (first & 63u) : 0u;
        uint64_t hi = (w == (last >> 6))  ? (last & 63u)  : 63u;
        uint64_t mask = (hi == 63u ? ~UINT64_C(0) : (UINT64_C(2) << hi) - 1u) & ~((UINT64_C(1) << lo) - 1u);
        if ((atomic_load_explicit(&gpu_page_bits[w], memory_order_relaxed) & mask) != mask) {
            atomic_fetch_or_explicit(&gpu_page_bits[w], mask, memory_order_relaxed);
        }
    }
    uint64_t c0 = addr >> 21;
    uint64_t c1 = (end - 1u) >> 21;
    for (uint64_t c = c0; c <= c1; ++c) {
        uint64_t cw = c >> 6;
        uint64_t cm = UINT64_C(1) << (c & 63u);
        if ((atomic_load_explicit(&gpu_chunk_bits[cw], memory_order_relaxed) & cm) == 0) {
            atomic_fetch_or_explicit(&gpu_chunk_bits[cw], cm, memory_order_relaxed);
        }
    }
}

static inline bool any_gpu_chunk(uintptr_t addr, size_t size) {
    if (!size || addr >= GPU_BIT_LIMIT) return false;
    uintptr_t end = addr + size;
    if (end < addr || end > GPU_BIT_LIMIT) end = GPU_BIT_LIMIT;
    uint64_t c0 = addr >> 21;
    uint64_t c1 = (end - 1u) >> 21;
    uint64_t cw0 = c0 >> 6;
    if (__builtin_expect(c0 == c1, 1)) {
        return (atomic_load_explicit(&gpu_chunk_bits[cw0], memory_order_relaxed) & (UINT64_C(1) << (c0 & 63u))) != 0;
    }
    for (uint64_t c = c0; c <= c1; ++c) {
        if (atomic_load_explicit(&gpu_chunk_bits[c >> 6], memory_order_relaxed) & (UINT64_C(1) << (c & 63u))) return true;
    }
    return false;
}

static inline bool any_gpu_page(uintptr_t addr, size_t size) {
    if (!gpu_page_bits || !size || addr >= GPU_BIT_LIMIT) return false;
    uintptr_t end = addr + size;
    if (end < addr || end > GPU_BIT_LIMIT) end = GPU_BIT_LIMIT;
    uint64_t first = addr >> 12;
    uint64_t last  = (end - 1u) >> 12;
    if (__builtin_expect((first >> 6) == (last >> 6), 1)) {
        uint64_t lo = first & 63u;
        uint64_t hi = last & 63u;
        uint64_t mask = (hi == 63u ? ~UINT64_C(0) : (UINT64_C(2) << hi) - 1u) & ~((UINT64_C(1) << lo) - 1u);
        return (atomic_load_explicit(&gpu_page_bits[first >> 6], memory_order_relaxed) & mask) != 0;
    }
    for (uint64_t w = first >> 6; w <= (last >> 6); ++w) {
        uint64_t lo = (w == (first >> 6)) ? (first & 63u) : 0u;
        uint64_t hi = (w == (last >> 6))  ? (last & 63u)  : 63u;
        uint64_t mask = (hi == 63u ? ~UINT64_C(0) : (UINT64_C(2) << hi) - 1u) & ~((UINT64_C(1) << lo) - 1u);
        if (atomic_load_explicit(&gpu_page_bits[w], memory_order_relaxed) & mask) return true;
    }
    return false;
}

static inline uint64_t fnv1a_bytes(const uint8_t *data, size_t size) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) {
        h = (h ^ data[i]) * UINT64_C(1099511628211);
    }
    return h;
}

static inline bool sop_configured(const char *name, const char *value) {
    const char *s = getenv(name);
    return s && !strcmp(s, value);
}

static uint32_t *gpu_write_ticks = NULL;

static void mark_gpu_write_tick(void *bc, uintptr_t addr, size_t len) {
    if (!gpu_write_ticks || !bc || !len) return;
    if (addr >= GPU_BIT_LIMIT) return;
    void *sched = *(void *const *)((const uint8_t *)bc + 0x21c8);
    if (!sched) return;
    uint32_t tick = (uint32_t)__atomic_load_n((const uint64_t *)((const uint8_t *)sched + 0x40), __ATOMIC_ACQUIRE);
    if (!tick) tick = 1u;
    size_t max_len = (size_t)(GPU_BIT_LIMIT - addr);
    if (len > max_len) len = max_len;
    uintptr_t p = addr >> 12;
    uintptr_t end = (addr + len - 1u) >> 12;
    for (; p <= end; ++p) {
        __atomic_store_n(&gpu_write_ticks[p], tick, __ATOMIC_RELEASE);
    }
}

static int uma_range_write_done(void *bc, uint64_t addr, uint64_t len) {
    if (!gpu_write_ticks || !bc || !len) return 0;
    if (addr >= GPU_BIT_LIMIT) return 0;
    void *sched = *(void *const *)((const uint8_t *)bc + 0x21c8);
    if (!sched) return 0;
    uint32_t completed = (uint32_t)__atomic_load_n((const uint64_t *)((const uint8_t *)sched + 0x38), __ATOMIC_ACQUIRE);
    uint64_t end_addr = addr + len;
    if (end_addr > GPU_BIT_LIMIT) return 0;
    uintptr_t p = (uintptr_t)(addr >> 12);
    uintptr_t end_p = (uintptr_t)((end_addr - 1u) >> 12);
    uint32_t seen_any = 0;
    for (; p <= end_p; ++p) {
        uint32_t wt = __atomic_load_n(&gpu_write_ticks[p], __ATOMIC_ACQUIRE);
        if (wt) {
            seen_any = 1;
            if ((int32_t)(completed - wt) < 0) return 0;
        }
    }
    return seen_any ? 1 : 0;
}

static void init_uma_readback(void);
_Alignas(64) static _Atomic int vk_disp_state = 0; // 0=uninit, 1=initing, 2=ready, -1=disabled
static void ensure_vk_disp_init(void *bc);
static inline void ensure_vk_disp_init_fast(void *bc) {
    if (__builtin_expect(atomic_load_explicit(&vk_disp_state, memory_order_relaxed) == 0, 0)) {
        ensure_vk_disp_init(bc);
    }
}


extern int fps15_cached_mapped(uintptr_t address, uint64_t size);
__attribute__((noinline)) static void fps15_dec_page_refs(_Atomic(uint32_t) *const *chunks, uint64_t p_lo, uint64_t p_hi);
__attribute__((noinline)) static void fps15_inc_page_refs(_Atomic(uint32_t) * _Atomic *chunks, uint64_t p_lo, uint64_t p_hi);
static void patch_drawrecord_fetch_copy(void) {
    static int patched = 0;
    if (patched) return;
    patched = 1;
    void *sym = dlsym(RTLD_DEFAULT, "_ZN6Vulkan10Rasterizer10DrawRecordEPKNS_16GraphicsPipelineEPKNS_12PreparedDrawEbj");
    if (!sym) return;
    uintptr_t base = (uintptr_t)sym - UINT64_C(0x17e938c);
    struct PatchWord { uintptr_t off; uint32_t expected; uint32_t repl; };
    static const struct PatchWord pw[] = {
        { 0x17e982c, 0x910423e0u, 0x79449109u }, // ldrh w9, [x8, #0x248]
        { 0x17e9830, 0x9108a101u, 0x790253e9u }, // strh w9, [sp, #0x128]
        { 0x17e9834, 0x94001dd2u, 0x39494108u }, // ldrb w8, [x8, #0x250]
        { 0x17e983c, 0x3944c3e8u, 0xd503201fu }, // nop
        { 0x17e9a24, 0xf9408be0u, 0x14000006u }, // b +0x18 -> 0x17e9a3c
        { 0x17ea940, 0x910423e0u, 0x79449289u }, // ldrh w9, [x20, #0x248]
        { 0x17ea944, 0x9108a281u, 0x790253e9u }, // strh w9, [sp, #0x128]
        { 0x17ea948, 0x9400198du, 0x39494288u }, // ldrb w8, [x20, #0x250]
        { 0x17ea950, 0x3944c3e8u, 0xd503201fu }, // nop
        { 0x17eaa18, 0xf9408be0u, 0x14000006u }, // b +0x18 -> 0x17eaa30
        { 0x17eabf4, 0xf9408be0u, 0x17ffff8fu }, // b -0x1c4 -> 0x17eaa30
    };
    const size_t n = sizeof(pw) / sizeof(pw[0]);
    for (size_t i = 0; i < n; ++i) {
        if (*(const uint32_t *)(base + pw[i].off) != pw[i].expected) {
            fprintf(stderr, "SOP fps13 DrawRecord mismatch at 0x%zx: got 0x%08x\n",
                    (size_t)pw[i].off, *(const uint32_t *)(base + pw[i].off));
            return;
        }
    }
    uintptr_t pg_lo = (base + 0x17e982c) & ~(uintptr_t)4095u;
    uintptr_t pg_hi = ((base + 0x17eabf4 + 4u) + 4095u) & ~(uintptr_t)4095u;
    if (mprotect((void *)pg_lo, pg_hi - pg_lo, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        fprintf(stderr, "SOP fps13 mprotect RWX failed\n");
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        *(volatile uint32_t *)(base + pw[i].off) = pw[i].repl;
    }
    __builtin___clear_cache((char *)(base + 0x17e982c), (char *)(base + 0x17eabf8));
    mprotect((void *)pg_lo, pg_hi - pg_lo, PROT_READ | PROT_EXEC);

    // Eliminate dead fmt::v10::vformat call in RefreshImage (0x189c840) whose string is freed unused at 0x189c858.
    uintptr_t rf_va = base + UINT64_C(0x189c840);
    if (*(const uint32_t *)rf_va == 0x97cb504cu && *(const uint32_t *)(rf_va + 4u) == 0x3941e3e8u) {
        uintptr_t rpg = rf_va & ~(uintptr_t)4095u;
        if (mprotect((void *)rpg, 4096u, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
            *(volatile uint32_t *)rf_va = 0x3901e3ffu; // strb wzr, [sp, #120]
            __builtin___clear_cache((char *)rf_va, (char *)(rf_va + 4u));
            mprotect((void *)rpg, 4096u, PROT_READ | PROT_EXEC);
        }
    } else {
        fprintf(stderr, "SOP fps15 RefreshImage mismatch: 0x%08x\n", *(const uint32_t *)rf_va);
    }

    // fps15 Patch A: Core::CachedMapped (0x1974c18) -> fps15_cached_mapped (8-slot MRU TLS cache, 0 PLTs)
    uintptr_t cm_va = base + UINT64_C(0x1974c18);
    if (*(const uint32_t *)cm_va == 0xd10183ffu && *(const uint32_t *)(cm_va + 4u) == 0xa9027bfdu) {
        uintptr_t cpg_lo = cm_va & ~(uintptr_t)4095u;
        uintptr_t cpg_hi = (cm_va + 16u + 4095u) & ~(uintptr_t)4095u;
        if (mprotect((void *)cpg_lo, cpg_hi - cpg_lo, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
            uint64_t tgt = (uint64_t)(uintptr_t)&fps15_cached_mapped;
            volatile uint32_t *w = (volatile uint32_t *)cm_va;
            w[0] = 0x58000050u; // ldr x16, .+8
            w[1] = 0xd61f0200u; // br x16
            w[2] = (uint32_t)tgt;
            w[3] = (uint32_t)(tgt >> 32);
            __builtin___clear_cache((char *)cm_va, (char *)(cm_va + 16u));
            mprotect((void *)cpg_lo, cpg_hi - cpg_lo, PROT_READ | PROT_EXEC);
        }
    } else {
        fprintf(stderr, "SOP fps15 CachedMapped mismatch: 0x%08x\n", *(const uint32_t *)cm_va);
    }

    // fps15 Patch B: TemporalUpscaler::OnFrameStart (0x1866fb4) getenv("BB_RENDER_RES") skip when unset
    const char *rres = getenv("BB_RENDER_RES");
    if (!rres || !rres[0]) {
        uintptr_t ofs_va = base + UINT64_C(0x1866fb4);
        if (*(const uint32_t *)ofs_va == 0x9408df57u && *(const uint32_t *)(ofs_va + 4u) == 0xb40000c0u) {
            uintptr_t opg = ofs_va & ~(uintptr_t)4095u;
            if (mprotect((void *)opg, 4096u, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
                *(volatile uint32_t *)ofs_va = 0xaa1f03e0u; // mov x0, xzr
                __builtin___clear_cache((char *)ofs_va, (char *)(ofs_va + 4u));
                mprotect((void *)opg, 4096u, PROT_READ | PROT_EXEC);
            }
        } else {
            fprintf(stderr, "SOP fps15 OnFrameStart mismatch: 0x%08x\n", *(const uint32_t *)ofs_va);
        }
    }

    // fps15 Patch C: TextureCache::FreeImage page-ref loop (0x18989ac..0x18989e0) -> fps15_dec_page_refs
    uintptr_t fi_va = base + UINT64_C(0x18989ac);
    if (*(const uint32_t *)fi_va == 0x9104a277u && *(const uint32_t *)(fi_va + 4u) == 0x14000004u) {
        uintptr_t fpg_lo = fi_va & ~(uintptr_t)4095u;
        uintptr_t fpg_hi = (fi_va + 32u + 4095u) & ~(uintptr_t)4095u;
        if (mprotect((void *)fpg_lo, fpg_hi - fpg_lo, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
            uint64_t tgt = (uint64_t)(uintptr_t)&fps15_dec_page_refs;
            volatile uint32_t *w = (volatile uint32_t *)fi_va;
            w[0] = 0x9104a260u; // add x0, x19, #0x128
            w[1] = 0xaa1503e1u; // mov x1, x21
            w[2] = 0xaa1603e2u; // mov x2, x22
            w[3] = 0x58000090u; // ldr x16, .+16
            w[4] = 0xd63f0200u; // blr x16
            w[5] = 0x14000008u; // b 0x18989e0
            w[6] = 0xd503201fu; // nop
            w[7] = (uint32_t)tgt;
            w[8] = (uint32_t)(tgt >> 32);
            __builtin___clear_cache((char *)fi_va, (char *)(fi_va + 36u));
            mprotect((void *)fpg_lo, fpg_hi - fpg_lo, PROT_READ | PROT_EXEC);
        }
    } else {
        fprintf(stderr, "SOP fps15 FreeImage mismatch: 0x%08x\n", *(const uint32_t *)fi_va);
    }

    // fps15 Patch D: TextureCache::TrackImage page-ref loop (0x189d790..0x189d7e0) -> fps15_inc_page_refs
    uintptr_t ti_va = base + UINT64_C(0x189d790);
    if (*(const uint32_t *)ti_va == 0x9104a019u && *(const uint32_t *)(ti_va + 4u) == 0x14000007u) {
        uintptr_t tpg_lo = ti_va & ~(uintptr_t)4095u;
        uintptr_t tpg_hi = (ti_va + 40u + 4095u) & ~(uintptr_t)4095u;
        if (mprotect((void *)tpg_lo, tpg_hi - tpg_lo, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
            uint64_t tgt = (uint64_t)(uintptr_t)&fps15_inc_page_refs;
            volatile uint32_t *w = (volatile uint32_t *)ti_va;
            w[0] = 0x9104a300u; // add x0, x24, #0x128
            w[1] = 0xaa1403e1u; // mov x1, x20
            w[2] = 0xaa1603e2u; // mov x2, x22
            w[3] = 0x580000b0u; // ldr x16, .+20
            w[4] = 0xd63f0200u; // blr x16
            w[5] = 0x1400000fu; // b 0x189d7e0
            w[6] = 0xd503201fu; // nop
            w[7] = 0xd503201fu; // nop
            w[8] = (uint32_t)tgt;
            w[9] = (uint32_t)(tgt >> 32);
            __builtin___clear_cache((char *)ti_va, (char *)(ti_va + 40u));
            mprotect((void *)tpg_lo, tpg_hi - tpg_lo, PROT_READ | PROT_EXEC);
        }
    } else {
        fprintf(stderr, "SOP fps15 TrackImage mismatch: 0x%08x\n", *(const uint32_t *)ti_va);
    }
}

static void init_programs(void) {
    real_refresh_gfx  = dlsym(RTLD_NEXT, S(SYM_REFRESH_GFX));
    real_try_prepared = dlsym(RTLD_NEXT, S(SYM_TRY_PREPARED));
    real_refresh_cs   = dlsym(RTLD_NEXT, S(SYM_REFRESH_CS));
    real_fetch_dec    = dlsym(RTLD_NEXT, S(SYM_FETCH_DEC));
    real_trace_bind   = dlsym(RTLD_NEXT, S(SYM_TRACE_BIND));
    real_note_gpu     = dlsym(RTLD_NEXT, S(SYM_NOTE_GPU));
    real_note_lgpu    = dlsym(RTLD_NEXT, S(SYM_NOTE_LGPU));
    real_read_mem     = dlsym(RTLD_NEXT, S(SYM_READ_MEM));
    real_download_mem = dlsym(RTLD_NEXT, S(SYM_DOWNLOAD_MEM));
    real_ensure_res   = dlsym(RTLD_NEXT, S(SYM_ENSURE_RES));
    real_rt_copy_buf  = dlsym(RTLD_NEXT, S(SYM_RT_COPY_BUF));
    real_sched_finish = dlsym(RTLD_NEXT, S(SYM_SCHED_FINISH));
    real_vma_inval    = dlsym(RTLD_NEXT, S(SYM_VMA_INVAL));
    real_get_sampler  = dlsym(RTLD_NEXT, S(SYM_GET_SAMPLER));
    real_run_srt      = dlsym(RTLD_NEXT, S(SYM_RUN_SRT));
    patch_drawrecord_fetch_copy();
    if (!real_refresh_gfx || !real_refresh_cs || !real_fetch_dec ||
        !real_trace_bind || !real_read_mem ||
        !sop_configured("BB_READBACKS", "2") || sysconf(_SC_PAGESIZE) != 4096 ||
        sop_configured("SOP_SHADER_MIRRORS", "0")) {
        atomic_store(&mirrors_stopped, 1);
        fprintf(stderr, "SOP sync v3: disabled\n");
        return;
    }
    Dl_info lib;
    if (!dladdr((void*)real_refresh_gfx, &lib) ||
        (uintptr_t)real_refresh_gfx - (uintptr_t)lib.dli_fbase != 0x17a2754 ||
        (uintptr_t)real_refresh_cs  - (uintptr_t)lib.dli_fbase != 0x17a24fc) {
        atomic_store(&mirrors_stopped, 1);
        fprintf(stderr, "SOP sync v3: ABI mismatch\n");
        return;
    }
    if (!real_try_prepared ||
        (uintptr_t)real_try_prepared - (uintptr_t)lib.dli_fbase != 0x179d134 ||
        sop_configured("SOP_TRY_PREPARED_MIRROR", "0")) {
        atomic_store(&try_prepared_mirror_enabled, 0);
    }
    void *bits = mmap(NULL, GPU_BIT_LIMIT >> 15, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (bits == MAP_FAILED) {
        atomic_store(&mirrors_stopped, 1);
        return;
    }
    gpu_page_bits = (_Atomic(uint64_t)*)bits;
    void *wticks = mmap(NULL, (GPU_BIT_LIMIT >> 12) * sizeof(uint32_t), PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (wticks != MAP_FAILED) {
        gpu_write_ticks = (uint32_t *)wticks;
    }
    // Seed the known static mixed shader/output pages from FPS5 cleanly.
    mark_gpu_pages(UINT64_C(0x1076a00000), 8192);
    init_uma_readback();
    fprintf(stderr, "SOP sync v3: active (gfx+try_prepared=%d+cs+fetch)\n",
            atomic_load_explicit(&try_prepared_mirror_enabled, memory_order_relaxed));
}

static _Thread_local const MirrorEntry *hot_mirror[256];

static uint8_t *lookup_or_create_mirror(uintptr_t guest, const uint8_t *bytes, uint32_t size, uint8_t kind) {
    const size_t slot = ((guest >> 4) ^ (guest >> 12) ^ kind) & 255u;
    const MirrorEntry *prior = hot_mirror[slot];
    if (prior && prior->guest == guest && prior->kind == kind &&
        prior->size == size && !memcmp(prior->view, bytes, size)) {
        return prior->view;
    }
    uint64_t h = fnv1a_bytes(bytes, size);
    uint64_t idx_base = ((guest >> 4) ^ h) & MIRROR_MASK;
    pthread_mutex_lock(&mirror_mu);
    for (uint32_t probe = 0; probe < 64; ++probe) {
        uint32_t idx = (uint32_t)((idx_base + probe) & MIRROR_MASK);
        MirrorEntry *e = &mirror_table[idx];
        if (!e->view) {
            uint8_t *v = alloc_mirror_bytes(size);
            if (v) {
                memcpy(v, bytes, size);
                e->guest = guest;
                e->hash  = h;
                e->size  = size;
                e->kind  = kind;
                e->view  = v;
                hot_mirror[slot] = e;
            }
            pthread_mutex_unlock(&mirror_mu);
            return v;
        }
        if (e->guest == guest && e->size == size && e->kind == kind &&
            e->hash == h && !memcmp(e->view, bytes, size)) {
            hot_mirror[slot] = e;
            uint8_t *v = e->view;
            pthread_mutex_unlock(&mirror_mu);
            return v;
        }
    }
    pthread_mutex_unlock(&mirror_mu);
    return NULL;
}

static const uint8_t *mirror_orbshdr(uintptr_t addr) {
    if (atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) return NULL;
    if (addr < UINT64_C(0x1000000000) || addr >= GPU_BIT_LIMIT || (addr & 0xffu)) return NULL;
    // Fast-path: check a 64 KiB span first; most programs are < 16 KiB.
    if (!any_gpu_page(addr, 65536)) return NULL;

    uint64_t phys;
    uintptr_t end;
    if (!runtime_memory_direct_phys(addr, &phys, &end) || end - addr < 64) return NULL;

    uint32_t hdr[2] = {0, 0};
    runtime_memory_read_backing(addr, hdr, sizeof(hdr));
    if (hdr[0] != 0xbeeb03ffu || hdr[1] == 0 || hdr[1] > 0x4000u) return NULL;

    size_t footer_off = 8u + (size_t)hdr[1] * 8u;
    size_t total = footer_off + 64u;
    if (end - addr < total || total > 262144u) return NULL;
    // Confirm the actual program span touches a GPU-written page.
    if (!any_gpu_page(addr, total)) return NULL;

    uint8_t stack_buf[4096];
    uint8_t *buf = total <= sizeof(stack_buf) ? stack_buf : (uint8_t *)malloc(total);
    if (!buf) return NULL;
    runtime_memory_read_backing(addr, buf, total);

    const uint8_t *footer = buf + footer_off;
    uint8_t *view = NULL;
    if (!memcmp(footer, "OrbShdr", 7)) {
        view = lookup_or_create_mirror(addr, buf, (uint32_t)total, 1);
    }
    if (buf != stack_buf) free(buf);
    return view;
}

static const uint8_t *mirror_fetch_shader(uintptr_t addr, bool *valid_fetch) {
    *valid_fetch = false;
    if (atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) return NULL;
    if (addr < UINT64_C(0x1000000000) || addr >= GPU_BIT_LIMIT || (addr & 3u)) return NULL;
    if (!any_gpu_page(addr, 256)) return NULL;

    uint64_t phys;
    uintptr_t end;
    if (!runtime_memory_direct_phys(addr, &phys, &end) || end - addr < 16) return NULL;

    size_t avail = end - addr;
    size_t n = avail < 64u ? avail : 64u;
    uint8_t buf[256];
    runtime_memory_read_backing(addr, buf, n);

    size_t dwords = n / 4u;
    for (size_t i = 0; i < dwords; ++i) {
        uint32_t w;
        memcpy(&w, buf + i * 4u, 4);
        if ((w & 0xff80ff00u) == 0xbe802000u) {
            uint32_t len = (uint32_t)((i + 1u) * 4u);
            if (len >= 8u && any_gpu_page(addr, len)) {
                *valid_fetch = true;
                return lookup_or_create_mirror(addr, buf, len, 2);
            }
            return NULL;
        }
    }
    if (avail > 64u) {
        uint32_t w0 = 0;
        memcpy(&w0, buf, 4);
        uint32_t top6 = w0 >> 26;
        // Only read 64..256 bytes if first dword looks like GCN scalar/buffer/SOPP instruction.
        if (top6 == 0x30u || top6 == 0x38u || top6 == 0x3au || top6 == 0x2fu || (w0 >> 25) == 0x5fu) {
            size_t n2 = avail < 256u ? avail : 256u;
            runtime_memory_read_backing(addr, buf, n2);
            size_t d2 = n2 / 4u;
            for (size_t i = 16u; i < d2 && i < 40u; ++i) {
                uint32_t w;
                memcpy(&w, buf + i * 4u, 4);
                if ((w & 0xff80ff00u) == 0xbe802000u) {
                    uint32_t len = (uint32_t)((i + 1u) * 4u);
                    if (len >= 8u && any_gpu_page(addr, len)) {
                        *valid_fetch = true;
                        return lookup_or_create_mirror(addr, buf, len, 2);
                    }
                    return NULL;
                }
            }
        }
    }
    return NULL;
}

static bool swap_stage_reg(uint8_t *reg, uint64_t *orig) {
    memcpy(orig, reg, 8);
    uintptr_t a = (*orig << 8) & UINT64_C(0xffffffffffff);
    if (!a) return false;
    const uint8_t *view = mirror_orbshdr(a);
    if (!view || ((uintptr_t)view & 255u) || ((uintptr_t)view >> 48)) return false;
    uint64_t tmp = (*orig & ~UINT64_C(0xffffffffff)) | ((uintptr_t)view >> 8);
    memcpy(reg, &tmp, 8);
    return true;
}

typedef struct {
    uint8_t *slot;
    uint64_t orig;
} SavedUd;

static const uint32_t k_gfx_stage_offs[6] = {0xb020u, 0xb120u, 0xb220u, 0xb320u, 0xb420u, 0xb520u};

static inline bool swap_stage_reg_fast(uint8_t *reg, uint64_t *orig) {
    uint64_t v;
    memcpy(&v, reg, 8);
    uintptr_t a = (v << 8) & UINT64_C(0xffffffffffff);
    if (a < UINT64_C(0x1000000000) || a >= GPU_BIT_LIMIT || (a & 0xffu) || !any_gpu_chunk(a, 65536)) {
        return false;
    }
    *orig = v;
    const uint8_t *view = mirror_orbshdr(a);
    if (!view || ((uintptr_t)view & 255u) || ((uintptr_t)view >> 48)) return false;
    uint64_t tmp = (v & ~UINT64_C(0xffffffffff)) | ((uintptr_t)view >> 8);
    memcpy(reg, &tmp, 8);
    return true;
}

static int swap_gfx_stages_and_ud(uint8_t *regs, uint64_t orig_prog[6],
                                  bool swapped_prog[6], SavedUd saved_ud[12],
                                  bool *any_swapped_out) {
    int ud_count = 0;
    bool any_sw = false;
    for (int s = 0; s < 6; ++s) {
        uint64_t pval = 0;
        memcpy(&pval, regs + k_gfx_stage_offs[s], 8);
        if (!pval) {
            swapped_prog[s] = false;
            continue;
        }
        bool swp = swap_stage_reg_fast(regs + k_gfx_stage_offs[s], &orig_prog[s]);
        swapped_prog[s] = swp;
        if (swp) any_sw = true;
        // Pixel stage (s == 0) never executes a GCN fetch shader; only scan vertex/geometry/hull stages.
        if (s != 0) {
            uint8_t *ud_base = regs + k_gfx_stage_offs[s] + 0x10u;
            uint32_t d[10];
            memcpy(d, ud_base, sizeof(d));
            for (int idx = 0; idx < 9 && ud_count < 12; ++idx) {
                uint32_t lo = d[idx], hi = d[idx + 1];
                if (__builtin_expect((hi - 0x10u) < 0x10u && (lo & 3u) == 0, 0)) {
                    uintptr_t p = ((uintptr_t)hi << 32) | lo;
                    if (any_gpu_chunk(p, 256)) {
                        bool ok = false;
                        const uint8_t *fview = mirror_fetch_shader(p, &ok);
                        if (fview && ((uintptr_t)fview >> 48) == 0) {
                            saved_ud[ud_count++] = (SavedUd){ud_base + idx * 4, p};
                            memcpy(ud_base + idx * 4, &fview, 8);
                            any_sw = true;
                            ++idx; // skip high half of matched 64-bit pointer
                        }
                    }
                }
            }
        }
    }
    *any_swapped_out = any_sw;
    return ud_count;
}

static void restore_gfx_stages_and_ud(uint8_t *regs, const uint64_t orig_prog[6],
                                      const bool swapped_prog[6], const SavedUd saved_ud[12],
                                      int ud_count) {
    for (int i = ud_count - 1; i >= 0; --i) {
        memcpy(saved_ud[i].slot, &saved_ud[i].orig, 8);
    }
    for (int s = 5; s >= 0; --s) {
        if (swapped_prog[s]) memcpy(regs + k_gfx_stage_offs[s], &orig_prog[s], 8);
    }
}

__attribute__((visibility("default"))) int SYM_REFRESH_GFX(void *obj, void *selection) {
    if (atomic_load_explicit(&mirrors_stopped, memory_order_relaxed))
        return real_refresh_gfx(obj, selection);

    uint8_t *regs;
    memcpy(&regs, selection, sizeof(regs));

    uint64_t orig_prog[6];
    bool     swapped_prog[6];
    SavedUd  saved_ud[12];
    bool     any_swapped = false;
    int      ud_count = swap_gfx_stages_and_ud(regs, orig_prog, swapped_prog, saved_ud, &any_swapped);

    tl_in_prog_check++;
    int result = real_refresh_gfx(obj, selection);
    tl_in_prog_check--;

    if (__builtin_expect(any_swapped, 0)) {
        restore_gfx_stages_and_ud(regs, orig_prog, swapped_prog, saved_ud, ud_count);
    }
    return result;
}

__attribute__((visibility("default"))) void *SYM_TRY_PREPARED(void *obj, const void *draw) {
    if (__builtin_expect(atomic_load_explicit(&mirrors_stopped, memory_order_relaxed) ||
        !atomic_load_explicit(&try_prepared_mirror_enabled, memory_order_relaxed) ||
        !real_try_prepared, 0)) {
        return real_try_prepared(obj, draw);
    }
    // Skip all stage/UD mirror scans when PreparedDraw is not ready (misses go straight to RefreshGraphicsStages).
    if (__builtin_expect(__atomic_load_n((const uint32_t *)draw, __ATOMIC_ACQUIRE) != 1u, 0)) {
        return NULL;
    }

    uint8_t *regs = *(uint8_t **)((uint8_t *)obj + 0x68);
    if (__builtin_expect(!regs, 0)) return real_try_prepared(obj, draw);
    uint64_t draw_gen = *(const uint64_t *)((const uint8_t *)draw + 8u);
    uint64_t regs_gen = *(const uint64_t *)(regs + 0x34130u);
    if (__builtin_expect(draw_gen != regs_gen, 0)) return NULL;

    uint64_t orig_prog[6];
    bool     swapped_prog[6];
    SavedUd  saved_ud[12];
    bool     any_swapped = false;
    int      ud_count = swap_gfx_stages_and_ud(regs, orig_prog, swapped_prog, saved_ud, &any_swapped);

    tl_in_prog_check++;
    void *result = real_try_prepared(obj, draw);
    tl_in_prog_check--;

    if (__builtin_expect(any_swapped, 0)) {
        restore_gfx_stages_and_ud(regs, orig_prog, swapped_prog, saved_ud, ud_count);
    }
    return result;
}

__attribute__((visibility("default"))) int SYM_REFRESH_CS(void *obj) {
    if (atomic_load_explicit(&mirrors_stopped, memory_order_relaxed))
        return real_refresh_cs(obj);

    uint8_t *regs = *(uint8_t **)((uint8_t *)obj + 0x68);
    int32_t idx = *(int32_t *)(regs + 0x3aa74u);
    uint8_t *cs_state = regs + (int64_t)idx * 464 + 0x34220u;
    uint8_t *reg = cs_state + 0x30u;

    uint64_t orig_cs = 0;
    bool swapped = swap_stage_reg(reg, &orig_cs);

    tl_in_prog_check++;
    int result = real_refresh_cs(obj);
    tl_in_prog_check--;

    if (swapped) memcpy(reg, &orig_cs, 8);
    return result;
}

__attribute__((visibility("default"))) int SYM_FETCH_DEC(const void *code) {
    if (!atomic_load_explicit(&mirrors_stopped, memory_order_relaxed) && code) {
        bool valid = false;
        const uint8_t *view = mirror_fetch_shader((uintptr_t)code, &valid);
        if (view) return real_fetch_dec((const void *)view);
    }
    tl_in_prog_check++;
    int r = real_fetch_dec(code);
    tl_in_prog_check--;
    return r;
}

__attribute__((visibility("default"))) void SYM_TRACE_BIND(void *obj, uintptr_t a, size_t n, bool write, int k) {
    ensure_vk_disp_init_fast(obj);
    if (write) {
        mark_gpu_write_tick(obj, a, n);
        if (!atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) {
            mark_gpu_pages(a, n);
        }
    }
    real_trace_bind(obj, a, n, write, k);
}

__attribute__((visibility("default"))) void SYM_NOTE_GPU(void *obj, uintptr_t a, size_t n) {
    ensure_vk_disp_init_fast(obj);
    mark_gpu_write_tick(obj, a, n);
    if (!atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) {
        mark_gpu_pages(a, n);
    }
    real_note_gpu(obj, a, n);
}

__attribute__((visibility("default"))) void SYM_NOTE_LGPU(void *obj, uintptr_t a, size_t n) {
    ensure_vk_disp_init_fast(obj);
    mark_gpu_write_tick(obj, a, n);
    if (!atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) {
        mark_gpu_pages(a, n);
    }
    real_note_lgpu(obj, a, n);
}

__attribute__((visibility("default"))) void SYM_READ_MEM(void *obj, uintptr_t addr, size_t size, bool is_write, bool imm) {
    ensure_vk_disp_init_fast(obj);
    if (tl_in_prog_check && !is_write && !atomic_load_explicit(&mirrors_stopped, memory_order_relaxed)) {
        mark_gpu_pages(addr, size ? size : 4096u);
    }
    real_read_mem(obj, addr, size, is_write, imm);
}

// ---------------- Phase 2: UMA Direct Residency Readback ----------------
typedef struct {
    uint64_t block_start;
    uint64_t block_end;
    uint64_t mem;
    uint64_t mem_block_offset;
} UmaBacking;

typedef struct {
    uint64_t src_off;
    uint64_t dst_off;
    uint64_t size;
} UmaVkBufferCopy;

typedef struct {
    uint32_t sType;
    uint32_t pad;
    const void *pNext;
    uint64_t memory;
    uint64_t offset;
    uint64_t size;
} UmaMappedRange;

#define UMA_MAP_SLOTS 128u
typedef struct {
    uint64_t mem;
    void *mapped;
} UmaMapSlot;

typedef struct {
    uint64_t guest_start;
    uint64_t dst_off;
    uint64_t size;
} UmaSlice;

typedef struct {
    int active;
    void *bc;
    const void *buf;
    uint64_t buf_cpu;
    uint64_t buf_vk;
    uint64_t dst_vk;
    uint8_t *dst_map;
    uint64_t dst_map_sz;
    int uma_ok;
    int skip_vk;
    int skip_finish;
    int skip_inval;
    uint8_t *uma_buf;
    size_t uma_cap;
    uint32_t nslices;
    UmaSlice slices[64];
} UmaDlTls;

#define UMA_BUF_SLOTS 4096u
typedef struct {
    uint64_t buf;
    uint64_t mem;
    uint64_t offset;
} UmaBufBind;

static _Thread_local UmaDlTls tl_dl;
// Lightweight atomic rwlock (0=unlocked, >0=readers, -1=writer) replacing bionic pthread_rwlock PLT calls.
static _Atomic(int32_t) uma_rw_state = 0;

static inline void uma_rw_rdlock(void) {
    int32_t s = atomic_load_explicit(&uma_rw_state, memory_order_relaxed);
    if (__builtin_expect(s >= 0 && atomic_compare_exchange_weak_explicit(
            &uma_rw_state, &s, s + 1, memory_order_acquire, memory_order_relaxed), 1)) {
        return;
    }
    for (unsigned spin = 0;; ++spin) {
        s = atomic_load_explicit(&uma_rw_state, memory_order_relaxed);
        if (s >= 0 && atomic_compare_exchange_weak_explicit(
                &uma_rw_state, &s, s + 1, memory_order_acquire, memory_order_relaxed)) {
            return;
        }
        if (spin > 64u) sched_yield();
    }
}
static inline void uma_rw_rdunlock(void) {
    atomic_fetch_sub_explicit(&uma_rw_state, 1, memory_order_release);
}
static inline void uma_rw_wrlock(void) {
    int32_t exp = 0;
    if (__builtin_expect(atomic_compare_exchange_weak_explicit(
            &uma_rw_state, &exp, -1, memory_order_acquire, memory_order_relaxed), 1)) {
        return;
    }
    for (unsigned spin = 0;; ++spin) {
        exp = 0;
        if (atomic_compare_exchange_weak_explicit(
                &uma_rw_state, &exp, -1, memory_order_acquire, memory_order_relaxed)) {
            return;
        }
        if (spin > 64u) sched_yield();
    }
}
static inline void uma_rw_wrunlock(void) {
    atomic_store_explicit(&uma_rw_state, 0, memory_order_release);
}

extern int fps15_cached_mapped(uintptr_t address, uint64_t size);

__attribute__((noinline))
static void fps15_dec_page_refs(_Atomic(uint32_t) *const *chunks, uint64_t p_lo, uint64_t p_hi) {
    uint64_t p = p_lo;
    while (p < p_hi) {
        uint64_t c = p >> 16;
        uint64_t next_chunk = (c + 1u) << 16;
        uint64_t end = p_hi < next_chunk ? p_hi : next_chunk;
        _Atomic(uint32_t) *chunk = __atomic_load_n(&chunks[c], __ATOMIC_ACQUIRE);
        if (chunk) {
            uint64_t lo = p & 0xffffu;
            uint64_t cnt = end - p;
            for (uint64_t k = 0; k < cnt; ++k) {
                atomic_fetch_add_explicit(&chunk[lo + k], UINT32_C(0xffffffff), memory_order_acq_rel);
            }
        }
        p = end;
    }
}

__attribute__((noinline))
static void fps15_inc_page_refs(_Atomic(uint32_t) * _Atomic *chunks, uint64_t p_lo, uint64_t p_hi) {
    uint64_t p = p_lo;
    while (p < p_hi) {
        uint64_t c = p >> 16;
        uint64_t next_chunk = (c + 1u) << 16;
        uint64_t end = p_hi < next_chunk ? p_hi : next_chunk;
        _Atomic(uint32_t) *chunk = atomic_load_explicit(&chunks[c], memory_order_acquire);
        if (__builtin_expect(!chunk, 0)) {
            _Atomic(uint32_t) *fresh = (_Atomic(uint32_t) *)calloc(65536u, sizeof(uint32_t));
            if (fresh) {
                _Atomic(uint32_t) *exp = NULL;
                if (atomic_compare_exchange_strong_explicit(&chunks[c], &exp, fresh, memory_order_release, memory_order_acquire)) {
                    chunk = fresh;
                } else {
                    free(fresh);
                    chunk = exp;
                }
            }
        }
        if (chunk) {
            uint64_t lo = p & 0xffffu;
            uint64_t cnt = end - p;
            for (uint64_t k = 0; k < cnt; ++k) {
                atomic_fetch_add_explicit(&chunk[lo + k], 1u, memory_order_acq_rel);
            }
        }
        p = end;
    }
}
static pthread_mutex_t uma_map_mu = PTHREAD_MUTEX_INITIALIZER;
static UmaMapSlot uma_map_cache[UMA_MAP_SLOTS];
static UmaBufBind uma_buf_binds[UMA_BUF_SLOTS];

static _Atomic int uma_mode_direct = 1;
static _Atomic int uma_mode_verify = 0;
static _Atomic int uma_force_inval = 0;
static _Atomic int uma_require_done = 1;
static _Atomic int vk_dedup_enabled = 1;
static _Atomic int vk_dedup_pd_enabled = 0;
static _Atomic int dedup_stats_enabled = 0;
static _Atomic uint64_t uma_hits = 0;
static _Atomic uint64_t uma_not_ready = 0;
static _Atomic uint64_t uma_staging_miss = 0;
static _Atomic uint64_t uma_fallbacks = 0;
static _Atomic uint64_t uma_verify_ok = 0;
static _Atomic uint64_t uma_verify_bad = 0;

// ---------------- Phase 3: Lock-Free TLS Vulkan Command Dedup ----------------
typedef struct {
    uint64_t sampler;
    uint64_t imageView;
    uint32_t imageLayout;
    uint32_t pad;
} DedupVkDescImg;

typedef struct {
    uint64_t buffer;
    uint64_t offset;
    uint64_t range;
} DedupVkDescBuf;

typedef struct {
    uint32_t sType;
    uint32_t pad;
    const void *pNext;
    uint64_t dstSet;
    uint32_t dstBinding;
    uint32_t dstArrayElement;
    uint32_t descriptorCount;
    uint32_t descriptorType;
    const DedupVkDescImg *pImageInfo;
    const DedupVkDescBuf *pBufferInfo;
    const uint64_t *pTexelBufferView;
} DedupVkWriteDesc;

_Static_assert(sizeof(DedupVkDescImg) == 24, "VkDescriptorImageInfo size");
_Static_assert(sizeof(DedupVkDescBuf) == 24, "VkDescriptorBufferInfo size");
_Static_assert(sizeof(DedupVkWriteDesc) == 64, "VkWriteDescriptorSet size");

#define DEDUP_PD_RAW_MAX 1536u
typedef struct {
    uint8_t valid;
    uint64_t layout;
    uint32_t count;
    uint32_t bytes_len;
    uint64_t hash;
    uint8_t raw[DEDUP_PD_RAW_MAX];
} DedupPushDesc;

#define DEDUP_PC_MAX    256u
#define DEDUP_VB_MAX    16u
#define DEDUP_TLS_SLOTS 4u
typedef struct {
    void *cmd;
    uint64_t pipe[2];
    uint64_t ib_buf;
    uint64_t ib_off;
    uint32_t ib_type;
    uint8_t  ib_valid;
    uint16_t vb_valid_mask;
    uint16_t vb_has2_mask;
    uint64_t vb_buf[DEDUP_VB_MAX];
    uint64_t vb_off[DEDUP_VB_MAX];
    uint64_t vb_sz[DEDUP_VB_MAX];
    uint64_t vb_stride[DEDUP_VB_MAX];
    uint64_t pc_layout;
    uint32_t pc_stages;
    uint64_t pc_word_mask;
    uint8_t  pc_data[DEDUP_PC_MAX];
} DedupFastSlot;

#define DEDUP_CMD_SLOTS 64u
typedef struct {
    pthread_mutex_t mu;
    void *cmd;
    DedupPushDesc pd[2][2];
} DedupPdSlot;

static DedupPdSlot dedup_pd_slots[DEDUP_CMD_SLOTS];
static _Atomic uint64_t dedup_global_epoch = 1;
static __thread DedupFastSlot dedup_tls[DEDUP_TLS_SLOTS];
static __thread uint32_t dedup_tls_mru = 0;
static __thread uint64_t dedup_tls_epoch = 0;

static _Atomic uint64_t dedup_pipe_calls = 0, dedup_pipe_skips = 0;
static _Atomic uint64_t dedup_pc_calls   = 0, dedup_pc_skips   = 0;
static _Atomic uint64_t dedup_pd_calls   = 0, dedup_pd_skips   = 0;
static _Atomic uint64_t dedup_ib_calls   = 0, dedup_ib_skips   = 0;
static _Atomic uint64_t dedup_vb_calls   = 0, dedup_vb_skips   = 0;

static int32_t (*real_vk_begin_cmd)(void*, const void*) = NULL;
static int32_t (*real_vk_reset_cmd)(void*, uint32_t) = NULL;
static void    (*real_vk_cmd_bind_pipe)(void*, uint32_t, uint64_t) = NULL;
static void    (*real_vk_cmd_push_const)(void*, uint64_t, uint32_t, uint32_t, uint32_t, const void*) = NULL;
static void    (*real_vk_cmd_push_desc)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const DedupVkWriteDesc*) = NULL;
static void    (*real_vk_cmd_bind_ib)(void*, uint64_t, uint64_t, uint32_t) = NULL;
static void    (*real_vk_cmd_bind_vb)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*) = NULL;
static void    (*real_vk_cmd_bind_vb2)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*, const uint64_t*, const uint64_t*) = NULL;
static void    (*real_vk_cmd_bind_sets)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t*, uint32_t, const uint32_t*) = NULL;

static inline void dedup_fast_clear(DedupFastSlot *s, void *cmd) {
    s->cmd = cmd;
    s->pipe[0] = 0;
    s->pipe[1] = 0;
    s->ib_valid = 0;
    s->vb_valid_mask = 0;
    s->vb_has2_mask = 0;
    s->pc_layout = 0;
    s->pc_stages = 0;
    s->pc_word_mask = 0;
}

static inline DedupFastSlot *dedup_fast_get(void *cmd) {
    uint64_t ep = atomic_load_explicit(&dedup_global_epoch, memory_order_relaxed);
    if (__builtin_expect(dedup_tls_epoch != ep, 0)) {
        for (uint32_t i = 0; i < DEDUP_TLS_SLOTS; ++i) dedup_tls[i].cmd = NULL;
        dedup_tls_epoch = ep;
    }
    DedupFastSlot *s0 = &dedup_tls[dedup_tls_mru];
    if (__builtin_expect(s0->cmd == cmd, 1)) return s0;
    for (uint32_t k = 1; k < DEDUP_TLS_SLOTS; ++k) {
        uint32_t idx = (dedup_tls_mru + k) & (DEDUP_TLS_SLOTS - 1u);
        if (dedup_tls[idx].cmd == cmd) {
            dedup_tls_mru = idx;
            return &dedup_tls[idx];
        }
    }
    uint32_t ev = (dedup_tls_mru + DEDUP_TLS_SLOTS - 1u) & (DEDUP_TLS_SLOTS - 1u);
    dedup_tls_mru = ev;
    dedup_fast_clear(&dedup_tls[ev], cmd);
    return &dedup_tls[ev];
}

static inline void dedup_fast_reset_local(void *cmd) {
    for (uint32_t i = 0; i < DEDUP_TLS_SLOTS; ++i) {
        if (dedup_tls[i].cmd == cmd) {
            dedup_fast_clear(&dedup_tls[i], NULL);
        }
    }
}

static inline DedupPdSlot *dedup_pd_lock_slot(void *cmd) {
    uint32_t idx = (uint32_t)(((uintptr_t)cmd >> 4) ^ ((uintptr_t)cmd >> 11)) & (DEDUP_CMD_SLOTS - 1u);
    DedupPdSlot *s = &dedup_pd_slots[idx];
    pthread_mutex_lock(&s->mu);
    if (s->cmd != cmd) {
        s->cmd = cmd;
        s->pd[0][0].valid = 0;
        s->pd[0][1].valid = 0;
        s->pd[1][0].valid = 0;
        s->pd[1][1].valid = 0;
    }
    return s;
}

static int32_t hook_vk_begin_cmd(void *cmd, const void *info) {
    dedup_fast_reset_local(cmd);
    if (__builtin_expect(atomic_load_explicit(&vk_dedup_pd_enabled, memory_order_relaxed), 0)) {
        uint32_t idx = (uint32_t)(((uintptr_t)cmd >> 4) ^ ((uintptr_t)cmd >> 11)) & (DEDUP_CMD_SLOTS - 1u);
        DedupPdSlot *s = &dedup_pd_slots[idx];
        pthread_mutex_lock(&s->mu);
        if (s->cmd == cmd) s->cmd = NULL;
        pthread_mutex_unlock(&s->mu);
    }
    return real_vk_begin_cmd(cmd, info);
}

static int32_t hook_vk_reset_cmd(void *cmd, uint32_t flags) {
    dedup_fast_reset_local(cmd);
    atomic_fetch_add_explicit(&dedup_global_epoch, 1, memory_order_relaxed);
    if (__builtin_expect(atomic_load_explicit(&vk_dedup_pd_enabled, memory_order_relaxed), 0)) {
        uint32_t idx = (uint32_t)(((uintptr_t)cmd >> 4) ^ ((uintptr_t)cmd >> 11)) & (DEDUP_CMD_SLOTS - 1u);
        DedupPdSlot *s = &dedup_pd_slots[idx];
        pthread_mutex_lock(&s->mu);
        if (s->cmd == cmd) s->cmd = NULL;
        pthread_mutex_unlock(&s->mu);
    }
    return real_vk_reset_cmd(cmd, flags);
}

static __thread uint64_t prof_tls_cur_gfx_pipe;
static void hook_vk_cmd_bind_pipe(void *cmd, uint32_t bp, uint64_t pipe) {
    int stats = atomic_load_explicit(&dedup_stats_enabled, memory_order_relaxed);
    if (__builtin_expect(stats, 0)) {
        uint64_t c = atomic_fetch_add_explicit(&dedup_pipe_calls, 1, memory_order_relaxed) + 1;
        if ((c % 20000u) == 0) {
            fprintf(stderr, "SOP vk_dedup: pipe=%llu/%llu pc=%llu/%llu pd=%llu/%llu ib=%llu/%llu vb=%llu/%llu\n",
                    (unsigned long long)atomic_load_explicit(&dedup_pipe_skips, memory_order_relaxed), (unsigned long long)c,
                    (unsigned long long)atomic_load_explicit(&dedup_pc_skips, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_pc_calls, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_pd_skips, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_pd_calls, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_ib_skips, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_ib_calls, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_vb_skips, memory_order_relaxed),
                    (unsigned long long)atomic_load_explicit(&dedup_vb_calls, memory_order_relaxed));
        }
    }
    if (bp == 0u && pipe) prof_tls_cur_gfx_pipe = pipe;
    if (__builtin_expect(bp <= 1u && pipe != 0, 1)) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        if (s->pipe[bp] == pipe) {
            if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_pipe_skips, 1, memory_order_relaxed);
            return;
        }
        s->pipe[bp] = pipe;
    }
    real_vk_cmd_bind_pipe(cmd, bp, pipe);
}

static void hook_vk_cmd_bind_ib(void *cmd, uint64_t buf, uint64_t off, uint32_t type) {
    int stats = atomic_load_explicit(&dedup_stats_enabled, memory_order_relaxed);
    if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_ib_calls, 1, memory_order_relaxed);
    DedupFastSlot *s = dedup_fast_get(cmd);
    if (s->ib_valid && s->ib_buf == buf && s->ib_off == off && s->ib_type == type) {
        if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_ib_skips, 1, memory_order_relaxed);
        return;
    }
    s->ib_valid = 1;
    s->ib_buf = buf;
    s->ib_off = off;
    s->ib_type = type;
    real_vk_cmd_bind_ib(cmd, buf, off, type);
}

static void hook_vk_cmd_bind_vb(void *cmd, uint32_t first, uint32_t count, const uint64_t *bufs, const uint64_t *offs) {
    int stats = atomic_load_explicit(&dedup_stats_enabled, memory_order_relaxed);
    if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_vb_calls, 1, memory_order_relaxed);
    if (__builtin_expect(count > 0 && first + count <= DEDUP_VB_MAX && bufs && offs, 1)) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        uint16_t want = (uint16_t)(((1u << count) - 1u) << first);
        if ((s->vb_valid_mask & want) == want && (s->vb_has2_mask & want) == 0) {
            int same = 1;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t slot = first + i;
                if (s->vb_buf[slot] != bufs[i] || s->vb_off[slot] != offs[i]) {
                    same = 0;
                    break;
                }
            }
            if (same) {
                if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_vb_skips, 1, memory_order_relaxed);
                return;
            }
        }
        s->vb_valid_mask |= want;
        s->vb_has2_mask &= (uint16_t)~want;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t slot = first + i;
            s->vb_buf[slot] = bufs[i];
            s->vb_off[slot] = offs[i];
        }
    } else if (first < DEDUP_VB_MAX && count > 0) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        uint32_t end = first + count;
        if (end > DEDUP_VB_MAX) end = DEDUP_VB_MAX;
        uint16_t clr = (uint16_t)(((1u << (end - first)) - 1u) << first);
        s->vb_valid_mask &= (uint16_t)~clr;
    }
    real_vk_cmd_bind_vb(cmd, first, count, bufs, offs);
}

static void hook_vk_cmd_bind_vb2(void *cmd, uint32_t first, uint32_t count, const uint64_t *bufs,
                                 const uint64_t *offs, const uint64_t *szs, const uint64_t *strides) {
    int stats = atomic_load_explicit(&dedup_stats_enabled, memory_order_relaxed);
    if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_vb_calls, 1, memory_order_relaxed);
    if (__builtin_expect(count > 0 && first + count <= DEDUP_VB_MAX && bufs && offs, 1)) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        uint16_t want = (uint16_t)(((1u << count) - 1u) << first);
        if ((s->vb_valid_mask & want) == want && (s->vb_has2_mask & want) == want) {
            int same = 1;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t slot = first + i;
                uint64_t sz = szs ? szs[i] : UINT64_MAX;
                uint64_t st = strides ? strides[i] : UINT64_MAX;
                if (s->vb_buf[slot] != bufs[i] || s->vb_off[slot] != offs[i] ||
                    s->vb_sz[slot] != sz || s->vb_stride[slot] != st) {
                    same = 0;
                    break;
                }
            }
            if (same) {
                if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_vb_skips, 1, memory_order_relaxed);
                return;
            }
        }
        s->vb_valid_mask |= want;
        s->vb_has2_mask |= want;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t slot = first + i;
            s->vb_buf[slot] = bufs[i];
            s->vb_off[slot] = offs[i];
            s->vb_sz[slot] = szs ? szs[i] : UINT64_MAX;
            s->vb_stride[slot] = strides ? strides[i] : UINT64_MAX;
        }
    } else if (first < DEDUP_VB_MAX && count > 0) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        uint32_t end = first + count;
        if (end > DEDUP_VB_MAX) end = DEDUP_VB_MAX;
        uint16_t clr = (uint16_t)(((1u << (end - first)) - 1u) << first);
        s->vb_valid_mask &= (uint16_t)~clr;
    }
    real_vk_cmd_bind_vb2(cmd, first, count, bufs, offs, szs, strides);
}

static void hook_vk_cmd_push_const(void *cmd, uint64_t layout, uint32_t stages, uint32_t off, uint32_t size, const void *vals) {
    int stats = atomic_load_explicit(&dedup_stats_enabled, memory_order_relaxed);
    if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_pc_calls, 1, memory_order_relaxed);
    if (__builtin_expect(vals != NULL && size > 0 && (uint64_t)off + size <= DEDUP_PC_MAX && ((off | size) & 3u) == 0, 1)) {
        DedupFastSlot *s = dedup_fast_get(cmd);
        uint32_t woff = off >> 2;
        uint32_t wcnt = size >> 2;
        uint64_t wmask = (wcnt == 64u) ? ~UINT64_C(0) : (((UINT64_C(1) << wcnt) - 1u) << woff);
        if (s->pc_layout == layout && s->pc_stages == stages) {
            if ((s->pc_word_mask & wmask) == wmask && memcmp(s->pc_data + off, vals, size) == 0) {
                if (__builtin_expect(stats, 0)) atomic_fetch_add_explicit(&dedup_pc_skips, 1, memory_order_relaxed);
                return;
            }
        } else {
            s->pc_layout = layout;
            s->pc_stages = stages;
            s->pc_word_mask = 0;
        }
        memcpy(s->pc_data + off, vals, size);
        s->pc_word_mask |= wmask;
    } else {
        DedupFastSlot *s = dedup_fast_get(cmd);
        s->pc_layout = 0;
        s->pc_word_mask = 0;
    }
    real_vk_cmd_push_const(cmd, layout, stages, off, size, vals);
}

static void hook_vk_cmd_push_desc(void *cmd, uint32_t bp, uint64_t layout, uint32_t set, uint32_t count, const DedupVkWriteDesc *writes) {
    atomic_fetch_add_explicit(&dedup_pd_calls, 1, memory_order_relaxed);
    if (bp <= 1u && set <= 1u && count > 0 && count <= 16u && writes) {
        uint8_t tmp[DEDUP_PD_RAW_MAX];
        uint32_t pos = 0;
        int pack_ok = 1;
        for (uint32_t i = 0; i < count; ++i) {
            const DedupVkWriteDesc *w = &writes[i];
            if (w->pNext != NULL || w->descriptorCount == 0 || w->descriptorCount > 32u) { pack_ok = 0; break; }
            uint32_t meta[4] = { w->dstBinding, w->dstArrayElement, w->descriptorCount, w->descriptorType };
            if (pos + sizeof(meta) > DEDUP_PD_RAW_MAX) { pack_ok = 0; break; }
            memcpy(tmp + pos, meta, sizeof(meta));
            pos += (uint32_t)sizeof(meta);
            uint32_t t = w->descriptorType;
            if (t <= 3u || t == 10u) {
                if (!w->pImageInfo) { pack_ok = 0; break; }
                uint32_t nb = w->descriptorCount * (uint32_t)sizeof(DedupVkDescImg);
                if (pos + nb > DEDUP_PD_RAW_MAX) { pack_ok = 0; break; }
                memcpy(tmp + pos, w->pImageInfo, nb);
                pos += nb;
            } else if (t >= 6u && t <= 9u) {
                if (!w->pBufferInfo) { pack_ok = 0; break; }
                uint32_t nb = w->descriptorCount * (uint32_t)sizeof(DedupVkDescBuf);
                if (pos + nb > DEDUP_PD_RAW_MAX) { pack_ok = 0; break; }
                memcpy(tmp + pos, w->pBufferInfo, nb);
                pos += nb;
            } else if (t == 4u || t == 5u) {
                if (!w->pTexelBufferView) { pack_ok = 0; break; }
                uint32_t nb = w->descriptorCount * 8u;
                if (pos + nb > DEDUP_PD_RAW_MAX) { pack_ok = 0; break; }
                memcpy(tmp + pos, w->pTexelBufferView, nb);
                pos += nb;
            } else { pack_ok = 0; break; }
        }
        if (pack_ok) {
            uint64_t h = fnv1a_bytes(tmp, pos);
            DedupPdSlot *s = dedup_pd_lock_slot(cmd);
            DedupPushDesc *pd = &s->pd[bp][set];
            if (pd->valid && pd->layout == layout && pd->count == count &&
                pd->bytes_len == pos && pd->hash == h && memcmp(pd->raw, tmp, pos) == 0) {
                pthread_mutex_unlock(&s->mu);
                atomic_fetch_add_explicit(&dedup_pd_skips, 1, memory_order_relaxed);
                return;
            }
            pd->valid = 1; pd->layout = layout; pd->count = count; pd->bytes_len = pos; pd->hash = h;
            memcpy(pd->raw, tmp, pos);
            pthread_mutex_unlock(&s->mu);
            real_vk_cmd_push_desc(cmd, bp, layout, set, count, writes);
            return;
        }
    }
    if (bp <= 1u && set <= 1u) {
        DedupPdSlot *s = dedup_pd_lock_slot(cmd);
        s->pd[bp][set].valid = 0;
        pthread_mutex_unlock(&s->mu);
    }
    real_vk_cmd_push_desc(cmd, bp, layout, set, count, writes);
}

static void hook_vk_cmd_bind_sets(void *cmd, uint32_t bp, uint64_t layout, uint32_t first,
                                  uint32_t count, const uint64_t *sets, uint32_t dyn_c, const uint32_t *dyn_o) {
    if (bp <= 1u) {
        DedupPdSlot *s = dedup_pd_lock_slot(cmd);
        for (uint32_t i = 0; i < count; ++i) {
            if (first + i <= 1u) s->pd[bp][first + i].valid = 0;
        }
        pthread_mutex_unlock(&s->mu);
    }
    real_vk_cmd_bind_sets(cmd, bp, layout, first, count, sets, dyn_c, dyn_o);
}

static void *uma_vk_dev = NULL;
static int32_t (*real_vk_map_mem)(void*, uint64_t, uint64_t, uint64_t, uint32_t, void**) = NULL;
static void    (*real_vk_unmap_mem)(void*, uint64_t) = NULL;
static int32_t (*real_vk_inval_ranges)(void*, uint32_t, const void*) = NULL;
static void    (*real_vk_free_mem)(void*, uint64_t, const void*) = NULL;
static int32_t (*real_vk_reset_fences)(void*, uint32_t, const uint64_t*) = NULL;
static int32_t (*real_vk_wait_fences)(void*, uint32_t, const uint64_t*, uint32_t, uint64_t) = NULL;
static void    (*real_vk_cmd_copy_buf)(void*, uint64_t, uint64_t, uint32_t, const UmaVkBufferCopy*) = NULL;
static void    (*real_vk_cmd_barrier)(void*, uint32_t, uint32_t, uint32_t, uint32_t, const void*, uint32_t, const void*, uint32_t, const void*) = NULL;
static void    (*real_vk_cmd_barrier2)(void*, const void*) = NULL;
static int32_t (*real_vk_queue_submit)(void*, uint32_t, const void*, uint64_t) = NULL;
static int32_t (*real_vk_queue_submit2)(void*, uint32_t, const void*, uint64_t) = NULL;
static void    (*real_vk_cmd_push_desc_core)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const DedupVkWriteDesc*) = NULL;
static void    (*real_vk_cmd_bind_vb2_ext)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*, const uint64_t*, const uint64_t*) = NULL;
static int32_t (*real_vk_bind_buf)(void*, uint64_t, uint64_t, uint64_t) = NULL;
static int32_t (*real_vk_bind_buf2)(void*, uint32_t, const void*) = NULL;
static int32_t (*real_vk_bind_buf2_khr)(void*, uint32_t, const void*) = NULL;

typedef struct {
    uint32_t sType;
    uint32_t pad;
    const void *pNext;
    uint64_t buffer;
    uint64_t memory;
    uint64_t memoryOffset;
} UmaBindBufInfo2;

static atomic_uint_fast64_t uma_dl_calls = 0;
static atomic_uint_fast64_t uma_copy_calls = 0;
static atomic_uint_fast64_t uma_copy_matched = 0;
static atomic_uint_fast64_t uma_wb_calls = 0;
static atomic_int uma_diag_once = 0;

static void *uma_lookup_map(uint64_t mem, int32_t *out_rc) {
    if (out_rc) *out_rc = -99;
    if (!mem || !real_vk_map_mem || !uma_vk_dev) return NULL;
    pthread_mutex_lock(&uma_map_mu);
    for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
        if (uma_map_cache[i].mem == mem) {
            void *p = uma_map_cache[i].mapped;
            pthread_mutex_unlock(&uma_map_mu);
            if (out_rc) *out_rc = 0;
            return p;
        }
    }
    void *mapped = NULL;
    int32_t rc = real_vk_map_mem(uma_vk_dev, mem, 0, UINT64_MAX, 0, &mapped);
    if (out_rc) *out_rc = rc;
    if (rc != 0 || !mapped) {
        pthread_mutex_unlock(&uma_map_mu);
        return NULL;
    }
    for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
        if (uma_map_cache[i].mem == 0) {
            uma_map_cache[i].mem = mem;
            uma_map_cache[i].mapped = mapped;
            pthread_mutex_unlock(&uma_map_mu);
            return mapped;
        }
    }
    pthread_mutex_unlock(&uma_map_mu);
    if (real_vk_unmap_mem) real_vk_unmap_mem(uma_vk_dev, mem);
    return NULL;
}

static int32_t hook_vk_map_mem(void *dev, uint64_t mem, uint64_t off, uint64_t size, uint32_t flags, void **pp) {
    int32_t rc = real_vk_map_mem(dev, mem, off, size, flags, pp);
    if (rc == 0 && mem && off == 0 && pp && *pp) {
        pthread_mutex_lock(&uma_map_mu);
        int saved = 0;
        for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
            if (uma_map_cache[i].mem == mem || uma_map_cache[i].mem == 0) {
                uma_map_cache[i].mem = mem;
                uma_map_cache[i].mapped = *pp;
                saved = 1;
                break;
            }
        }
        pthread_mutex_unlock(&uma_map_mu);
        (void)saved;
    }
    return rc;
}

static void hook_vk_unmap_mem(void *dev, uint64_t mem) {
    if (mem) {
        pthread_mutex_lock(&uma_map_mu);
        for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
            if (uma_map_cache[i].mem == mem) {
                uma_map_cache[i].mem = 0;
                uma_map_cache[i].mapped = NULL;
                break;
            }
        }
        pthread_mutex_unlock(&uma_map_mu);
    }
    real_vk_unmap_mem(dev, mem);
}

static void uma_record_buf_bind(uint64_t buf, uint64_t mem, uint64_t offset) {
    if (!buf || !mem) return;
    uint32_t h = (uint32_t)((buf >> 4) ^ (buf >> 13)) & (UMA_BUF_SLOTS - 1u);
    pthread_mutex_lock(&uma_map_mu);
    for (uint32_t p = 0; p < 32u; ++p) {
        UmaBufBind *e = &uma_buf_binds[(h + p) & (UMA_BUF_SLOTS - 1u)];
        if (e->buf == buf || e->buf == 0) {
            e->buf = buf;
            e->mem = mem;
            e->offset = offset;
            break;
        }
    }
    pthread_mutex_unlock(&uma_map_mu);
}

static uint8_t *uma_lookup_buf_map(uint64_t buf) {
    if (!buf) return NULL;
    uint32_t h = (uint32_t)((buf >> 4) ^ (buf >> 13)) & (UMA_BUF_SLOTS - 1u);
    uint64_t mem = 0, off = 0;
    pthread_mutex_lock(&uma_map_mu);
    for (uint32_t p = 0; p < 32u; ++p) {
        UmaBufBind *e = &uma_buf_binds[(h + p) & (UMA_BUF_SLOTS - 1u)];
        if (e->buf == buf) {
            mem = e->mem;
            off = e->offset;
            break;
        }
        if (e->buf == 0) break;
    }
    if (!mem) {
        pthread_mutex_unlock(&uma_map_mu);
        return NULL;
    }
    for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
        if (uma_map_cache[i].mem == mem && uma_map_cache[i].mapped) {
            uint8_t *res = (uint8_t *)uma_map_cache[i].mapped + off;
            pthread_mutex_unlock(&uma_map_mu);
            return res;
        }
    }
    pthread_mutex_unlock(&uma_map_mu);
    return NULL;
}

static int32_t hook_vk_bind_buf(void *dev, uint64_t buf, uint64_t mem, uint64_t off) {
    int32_t rc = real_vk_bind_buf(dev, buf, mem, off);
    if (rc == 0) uma_record_buf_bind(buf, mem, off);
    return rc;
}

static int32_t hook_vk_bind_buf2(void *dev, uint32_t count, const void *infos) {
    int32_t rc = real_vk_bind_buf2(dev, count, infos);
    if (rc == 0 && infos) {
        const UmaBindBufInfo2 *arr = (const UmaBindBufInfo2 *)infos;
        for (uint32_t i = 0; i < count; ++i) {
            uma_record_buf_bind(arr[i].buffer, arr[i].memory, arr[i].memoryOffset);
        }
    }
    return rc;
}

static int32_t hook_vk_bind_buf2_khr(void *dev, uint32_t count, const void *infos) {
    int32_t rc = real_vk_bind_buf2_khr(dev, count, infos);
    if (rc == 0 && infos) {
        const UmaBindBufInfo2 *arr = (const UmaBindBufInfo2 *)infos;
        for (uint32_t i = 0; i < count; ++i) {
            uma_record_buf_bind(arr[i].buffer, arr[i].memory, arr[i].memoryOffset);
        }
    }
    return rc;
}

static void hook_vk_free_mem(void *dev, uint64_t mem, const void *alloc) {
    if (mem) {
        pthread_mutex_lock(&uma_map_mu);
        for (uint32_t i = 0; i < UMA_MAP_SLOTS; ++i) {
            if (uma_map_cache[i].mem == mem) {
                if (real_vk_unmap_mem) real_vk_unmap_mem(dev, mem);
                uma_map_cache[i].mem = 0;
                uma_map_cache[i].mapped = NULL;
                break;
            }
        }
        pthread_mutex_unlock(&uma_map_mu);
    }
    real_vk_free_mem(dev, mem, alloc);
}

static atomic_int uma_hit_once = 0;

static int uma_read_from_backing(void *bc, uint64_t vaddr, uint8_t *dst, uint64_t size) {
    const uint8_t *bc_u8 = (const uint8_t *)bc;
    uint8_t uma_flag = *(const uint8_t *)(bc_u8 + 0x4a10);
    uint32_t shift = *(const uint32_t *)(bc_u8 + 0x4b6c);
    uint32_t mem_type = *(const uint32_t *)(bc_u8 + 0x4a14);
    if (uma_flag > 1) {
        int exp = 0;
        if (atomic_compare_exchange_strong(&uma_diag_once, &exp, 1))
            fprintf(stderr, "SOP uma_diag fail: flag=%u shift=%u mtype=%u\n", uma_flag, shift, mem_type);
        return 0;
    }
    if (shift < 12 || shift > 26) {
        int exp = 0;
        if (atomic_compare_exchange_strong(&uma_diag_once, &exp, 1))
            fprintf(stderr, "SOP uma_diag fail: bad shift=%u mtype=%u\n", shift, mem_type);
        return 0;
    }
    int need_inval = (mem_type == 2) || atomic_load_explicit(&uma_force_inval, memory_order_relaxed);

    uma_rw_rdlock();
    const UmaBacking *beg = *(const UmaBacking *const *)(bc_u8 + 0x3f28);
    const UmaBacking *end = *(const UmaBacking *const *)(bc_u8 + 0x3f30);
    size_t count = (beg && end && end > beg) ? (size_t)(end - beg) : 0;

    uint64_t pos = 0;
    int ok = (count > 0);
    int fail_why = ok ? 0 : 1;
    int32_t map_rc = 0;
    while (pos < size && ok) {
        uint64_t cur = vaddr + pos;
        uint64_t blk = cur >> shift;
        size_t lo = 0, hi = count;
        const UmaBacking *hit = NULL;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (beg[mid].block_end <= blk) {
                lo = mid + 1;
            } else if (beg[mid].block_start > blk) {
                hi = mid;
            } else {
                hit = &beg[mid];
                break;
            }
        }
        if (!hit || !hit->mem) {
            ok = 0; fail_why = 2;
            break;
        }
        void *mapped = uma_lookup_map(hit->mem, &map_rc);
        if (!mapped) {
            ok = 0; fail_why = 3;
            break;
        }
        uint64_t span_end = hit->block_end << shift;
        uint64_t avail = span_end - cur;
        uint64_t chunk = (size - pos < avail) ? (size - pos) : avail;
        uint64_t mem_off = (hit->mem_block_offset << shift) + (cur - (hit->block_start << shift));
        if (need_inval) {
            if (!real_vk_inval_ranges) {
                ok = 0; fail_why = 4;
                break;
            }
            uint64_t a_off = mem_off & ~UINT64_C(63);
            uint64_t a_end = (mem_off + chunk + 63u) & ~UINT64_C(63);
            UmaMappedRange r = {6u, 0u, NULL, hit->mem, a_off, a_end - a_off};
            if (real_vk_inval_ranges(uma_vk_dev, 1u, &r) != 0) {
                ok = 0; fail_why = 5;
                break;
            }
        }
        memcpy(dst + pos, (const uint8_t *)mapped + mem_off, (size_t)chunk);
        pos += chunk;
    }
    uma_rw_rdunlock();
    if (!ok) {
        int exp = 0;
        if (atomic_compare_exchange_strong(&uma_diag_once, &exp, 1))
            fprintf(stderr, "SOP uma_diag fail: why=%d flag=%u count=%zu shift=%u mtype=%u map_rc=%d vaddr=0x%llx\n",
                    fail_why, uma_flag, count, shift, mem_type, map_rc, (unsigned long long)vaddr);
    } else {
        int exp = 0;
        if (atomic_compare_exchange_strong(&uma_hit_once, &exp, 1))
            fprintf(stderr, "SOP uma_diag first_hit: flag=%u count=%zu shift=%u mtype=%u need_inval=%d vaddr=0x%llx sz=%llu\n",
                    uma_flag, count, shift, mem_type, need_inval, (unsigned long long)vaddr, (unsigned long long)size);
    }
    return ok;
}

static void hook_vk_cmd_copy_buf(void *cmd, uint64_t src, uint64_t dst, uint32_t count, const UmaVkBufferCopy *regions) {
    atomic_fetch_add_explicit(&uma_copy_calls, 1, memory_order_relaxed);
    if (tl_dl.active && src && src == tl_dl.buf_vk && regions && count > 0 && count <= 64) {
        atomic_fetch_add_explicit(&uma_copy_matched, 1, memory_order_relaxed);
        uint64_t max_end = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint64_t end = regions[i].dst_off + regions[i].size;
            if (end > max_end) max_end = end;
        }
        if (max_end > 0 && max_end <= (64u * 1024u * 1024u)) {
            if (tl_dl.uma_cap < max_end) {
                size_t new_cap = (size_t)((max_end + 4095u) & ~UINT64_C(4095));
                uint8_t *nb = (uint8_t *)realloc(tl_dl.uma_buf, new_cap);
                if (nb) {
                    tl_dl.uma_buf = nb;
                    tl_dl.uma_cap = new_cap;
                }
            }
            if (tl_dl.uma_buf && tl_dl.uma_cap >= max_end) {
                int ready = 1;
                if (atomic_load_explicit(&uma_require_done, memory_order_relaxed)) {
                    for (uint32_t i = 0; i < count; ++i) {
                        uint64_t guest_start = tl_dl.buf_cpu + regions[i].src_off;
                        if (!uma_range_write_done(tl_dl.bc, guest_start, regions[i].size)) {
                            ready = 0;
                            break;
                        }
                    }
                }
                if (!ready) {
                    atomic_fetch_add_explicit(&uma_not_ready, 1, memory_order_relaxed);
                } else {
                    int all_ok = 1;
                    for (uint32_t i = 0; i < count; ++i) {
                        uint64_t guest_start = tl_dl.buf_cpu + regions[i].src_off;
                        if (!uma_read_from_backing(tl_dl.bc, guest_start,
                                                   tl_dl.uma_buf + regions[i].dst_off,
                                                   regions[i].size)) {
                            all_ok = 0;
                            break;
                        }
                        tl_dl.slices[i].guest_start = guest_start;
                        tl_dl.slices[i].dst_off = regions[i].dst_off;
                        tl_dl.slices[i].size = regions[i].size;
                    }
                    if (all_ok) {
                        tl_dl.dst_vk = dst;
                        tl_dl.nslices = count;
                        tl_dl.uma_ok = 1;
                        atomic_fetch_add_explicit(&uma_hits, 1, memory_order_relaxed);
                    } else {
                        atomic_fetch_add_explicit(&uma_fallbacks, 1, memory_order_relaxed);
                    }
                }
            }
        }
    }
    real_vk_cmd_copy_buf(cmd, src, dst, count, regions);
}

static void hook_vk_cmd_barrier(void *cmd, uint32_t src_stage, uint32_t dst_stage, uint32_t dep,
                                uint32_t mc, const void *pm, uint32_t bc_c, const void *pb, uint32_t ic, const void *pi) {
    if (tl_dl.active && tl_dl.skip_vk) return;
    real_vk_cmd_barrier(cmd, src_stage, dst_stage, dep, mc, pm, bc_c, pb, ic, pi);
}

static void hook_vk_cmd_barrier2(void *cmd, const void *dep_info) {
    if (tl_dl.active && tl_dl.skip_vk) return;
    real_vk_cmd_barrier2(cmd, dep_info);
}

static int32_t hook_vk_queue_submit(void *q, uint32_t count, const void *submits, uint64_t fence) {
    if (tl_dl.active && tl_dl.skip_vk) return 0;
    return real_vk_queue_submit(q, count, submits, fence);
}

static int32_t hook_vk_queue_submit2(void *q, uint32_t count, const void *submits, uint64_t fence) {
    if (tl_dl.active && tl_dl.skip_vk) return 0;
    return real_vk_queue_submit2(q, count, submits, fence);
}

static int32_t hook_vk_wait_fences(void *dev, uint32_t count, const uint64_t *fences, uint32_t all, uint64_t timeout) {
    if (tl_dl.active && tl_dl.skip_vk) return 0;
    return real_vk_wait_fences(dev, count, fences, all, timeout);
}

static int32_t hook_vk_reset_fences(void *dev, uint32_t count, const uint64_t *fences) {
    if (tl_dl.active && tl_dl.skip_vk) return 0;
    return real_vk_reset_fences(dev, count, fences);
}

static void dump_p23_stats(void) {
    fprintf(stderr, "SOP uma_stats: dl=%llu copy=%llu match=%llu wb=%llu hits=%llu not_ready=%llu stg_miss=%llu fallbacks=%llu verify_ok=%llu verify_bad=%llu\n",
            (unsigned long long)atomic_load_explicit(&uma_dl_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_copy_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_copy_matched, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_wb_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_hits, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_not_ready, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_staging_miss, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_fallbacks, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_verify_ok, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&uma_verify_bad, memory_order_relaxed));
    fprintf(stderr, "SOP vk_dedup_final: pipe=%llu/%llu pc=%llu/%llu pd=%llu/%llu ib=%llu/%llu vb=%llu/%llu\n",
            (unsigned long long)atomic_load_explicit(&dedup_pipe_skips, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_pipe_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_pc_skips, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_pc_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_pd_skips, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_pd_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_ib_skips, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_ib_calls, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_vb_skips, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&dedup_vb_calls, memory_order_relaxed));
}

static atomic_int prof_enabled;
static void init_post_arena_prof(void);

static void init_uma_readback(void) {
    if (sop_configured("SOP_VK_DEDUP_PD", "1")) {
        atomic_store_explicit(&vk_dedup_pd_enabled, 1, memory_order_relaxed);
        for (uint32_t i = 0; i < DEDUP_CMD_SLOTS; ++i) {
            pthread_mutex_init(&dedup_pd_slots[i].mu, NULL);
        }
    }
    if (sop_configured("SOP_DEDUP_STATS", "1") || sop_configured("SOP_PROF_DETAIL", "1")) {
        atomic_store_explicit(&dedup_stats_enabled, 1, memory_order_relaxed);
    }
    atexit(dump_p23_stats);
    if (sop_configured("SOP_UMA_DIRECT_READBACK", "0")) {
        atomic_store_explicit(&uma_mode_direct, 0, memory_order_relaxed);
    }
    if (sop_configured("SOP_UMA_DIRECT_VERIFY", "1")) {
        atomic_store_explicit(&uma_mode_verify, 1, memory_order_relaxed);
    }
    if (sop_configured("SOP_UMA_INVALIDATE", "1")) {
        atomic_store_explicit(&uma_force_inval, 1, memory_order_relaxed);
    }
    if (sop_configured("SOP_UMA_REQUIRE_DONE", "0")) {
        atomic_store_explicit(&uma_require_done, 0, memory_order_relaxed);
    }
    if (sop_configured("SOP_VK_CMD_DEDUP", "0")) {
        atomic_store_explicit(&vk_dedup_enabled, 0, memory_order_relaxed);
    }
    init_post_arena_prof();
    int uma_on = atomic_load_explicit(&uma_mode_direct, memory_order_relaxed) ||
                 atomic_load_explicit(&uma_mode_verify, memory_order_relaxed);
    int dedup_on = atomic_load_explicit(&vk_dedup_enabled, memory_order_relaxed);
    int prof_on = atomic_load_explicit(&prof_enabled, memory_order_relaxed);
    if (!uma_on && !dedup_on && !prof_on) {
        atomic_store_explicit(&vk_disp_state, -1, memory_order_relaxed);
    }
    fprintf(stderr, "SOP p2/p3: uma_direct=%d uma_verify=%d req_done=%d inval=%d vk_dedup=%d\n",
            atomic_load_explicit(&uma_mode_direct, memory_order_relaxed),
            atomic_load_explicit(&uma_mode_verify, memory_order_relaxed),
            atomic_load_explicit(&uma_require_done, memory_order_relaxed),
            atomic_load_explicit(&uma_force_inval, memory_order_relaxed),
            dedup_on);
}

#include "post_arena_prof.inc"

static size_t find_unique_disp_slot(void **disp, size_t nslots, void *fn) {
    if (!fn) return (size_t)-1;
    size_t found = (size_t)-1;
    for (size_t i = 0; i < nslots; ++i) {
        if (disp[i] == fn) {
            if (found != (size_t)-1) return (size_t)-1;
            found = i;
        }
    }
    return found;
}

static void ensure_vk_disp_init(void *bc) {
    int st = atomic_load_explicit(&vk_disp_state, memory_order_acquire);
    if (st != 0) return;
    if (!bc) return;
    void *inst = *(void **)((uint8_t *)bc + 0x21c0);
    void *dev = inst ? *(void **)((uint8_t *)inst + 0x30) : NULL;
    void **disp = (void **)dlsym(RTLD_DEFAULT, "_ZN2vk6detail28defaultDispatchLoaderDynamicE");
    if (!disp || !dev || !disp[0x50 / 8] || !disp[0x320 / 8]) return;

    int expected = 0;
    if (!atomic_compare_exchange_strong(&vk_disp_state, &expected, 1)) return;

    void *(*get_proc)(void *, const char *) = (void *(*)(void *, const char *))disp[0x50 / 8];
    int uma_on = atomic_load_explicit(&uma_mode_direct, memory_order_relaxed) ||
                 atomic_load_explicit(&uma_mode_verify, memory_order_relaxed);
    int dedup_on = atomic_load_explicit(&vk_dedup_enabled, memory_order_relaxed);
    int uma_hooked = 0;
    int dedup_hooked = 0;

    if (uma_on) {
        void *p_map = get_proc(dev, "vkMapMemory");
        void *p_unmap = get_proc(dev, "vkUnmapMemory");
        void *p_inval = get_proc(dev, "vkInvalidateMappedMemoryRanges");
        void *p_free = get_proc(dev, "vkFreeMemory");
        void *p_reset = get_proc(dev, "vkResetFences");
        void *p_wait = get_proc(dev, "vkWaitForFences");
        void *p_copy = get_proc(dev, "vkCmdCopyBuffer");
        void *p_bar = get_proc(dev, "vkCmdPipelineBarrier");
        void *p_bar2 = get_proc(dev, "vkCmdPipelineBarrier2");
        void *p_sub = get_proc(dev, "vkQueueSubmit");
        void *p_sub2 = get_proc(dev, "vkQueueSubmit2");
        void *p_bindb = get_proc(dev, "vkBindBufferMemory");
        void *p_bindb2 = get_proc(dev, "vkBindBufferMemory2");
        void *p_bindb2k = get_proc(dev, "vkBindBufferMemory2KHR");
        if (p_map && p_unmap && p_free && p_reset && p_wait && p_copy && p_bar && p_sub &&
            disp[0xb0 / 8] == p_free && disp[0x128 / 8] == p_reset && disp[0x138 / 8] == p_wait &&
            disp[0x1e0 / 8] == p_copy && disp[0x210 / 8] == p_bar && disp[0x90 / 8] == p_sub) {
            uma_vk_dev = dev;
            real_vk_map_mem = (int32_t (*)(void*, uint64_t, uint64_t, uint64_t, uint32_t, void**))p_map;
            real_vk_unmap_mem = (void (*)(void*, uint64_t))p_unmap;
            real_vk_inval_ranges = (int32_t (*)(void*, uint32_t, const void*))p_inval;
            real_vk_free_mem = (void (*)(void*, uint64_t, const void*))p_free;
            real_vk_reset_fences = (int32_t (*)(void*, uint32_t, const uint64_t*))p_reset;
            real_vk_wait_fences = (int32_t (*)(void*, uint32_t, const uint64_t*, uint32_t, uint64_t))p_wait;
            real_vk_cmd_copy_buf = (void (*)(void*, uint64_t, uint64_t, uint32_t, const UmaVkBufferCopy*))p_copy;
            real_vk_cmd_barrier = (void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t, const void*, uint32_t, const void*, uint32_t, const void*))p_bar;
            real_vk_queue_submit = (int32_t (*)(void*, uint32_t, const void*, uint64_t))p_sub;

            __atomic_store_n(&disp[0xb0 / 8], (void *)hook_vk_free_mem, __ATOMIC_RELEASE);
            if (disp[0xb8 / 8] == p_map) __atomic_store_n(&disp[0xb8 / 8], (void *)hook_vk_map_mem, __ATOMIC_RELEASE);
            if (disp[0xc0 / 8] == p_unmap) __atomic_store_n(&disp[0xc0 / 8], (void *)hook_vk_unmap_mem, __ATOMIC_RELEASE);
            if (p_bindb && disp[0xe0 / 8] == p_bindb) {
                real_vk_bind_buf = (int32_t (*)(void*, uint64_t, uint64_t, uint64_t))p_bindb;
                __atomic_store_n(&disp[0xe0 / 8], (void *)hook_vk_bind_buf, __ATOMIC_RELEASE);
            }
            if (p_bindb2 && disp[0x450 / 8] == p_bindb2) {
                real_vk_bind_buf2 = (int32_t (*)(void*, uint32_t, const void*))p_bindb2;
                __atomic_store_n(&disp[0x450 / 8], (void *)hook_vk_bind_buf2, __ATOMIC_RELEASE);
            }
            if (p_bindb2k && disp[0xe00 / 8] == p_bindb2k) {
                real_vk_bind_buf2_khr = (int32_t (*)(void*, uint32_t, const void*))p_bindb2k;
                __atomic_store_n(&disp[0xe00 / 8], (void *)hook_vk_bind_buf2_khr, __ATOMIC_RELEASE);
            }
            __atomic_store_n(&disp[0x128 / 8], (void *)hook_vk_reset_fences, __ATOMIC_RELEASE);
            __atomic_store_n(&disp[0x138 / 8], (void *)hook_vk_wait_fences, __ATOMIC_RELEASE);
            __atomic_store_n(&disp[0x1e0 / 8], (void *)hook_vk_cmd_copy_buf, __ATOMIC_RELEASE);
            __atomic_store_n(&disp[0x210 / 8], (void *)hook_vk_cmd_barrier, __ATOMIC_RELEASE);
            __atomic_store_n(&disp[0x90 / 8], (void *)hook_vk_queue_submit, __ATOMIC_RELEASE);
            uma_hooked = 1;
            if (p_bar2 && disp[0x5b8 / 8] == p_bar2) {
                real_vk_cmd_barrier2 = (void (*)(void*, const void*))p_bar2;
                __atomic_store_n(&disp[0x5b8 / 8], (void *)hook_vk_cmd_barrier2, __ATOMIC_RELEASE);
                uma_hooked |= 2;
            }
            if (p_sub2 && disp[0x5c8 / 8] == p_sub2) {
                real_vk_queue_submit2 = (int32_t (*)(void*, uint32_t, const void*, uint64_t))p_sub2;
                __atomic_store_n(&disp[0x5c8 / 8], (void *)hook_vk_queue_submit2, __ATOMIC_RELEASE);
                uma_hooked |= 4;
            }
        } else {
            fprintf(stderr, "SOP vk_disp uma miss: free=%d rst=%d wait=%d copy=%d bar=%d sub=%d\n",
                    disp[0xb0 / 8] == p_free, disp[0x128 / 8] == p_reset, disp[0x138 / 8] == p_wait,
                    disp[0x1e0 / 8] == p_copy, disp[0x210 / 8] == p_bar, disp[0x90 / 8] == p_sub);
        }
    }

    if (dedup_on) {
        void *p_beg = get_proc(dev, "vkBeginCommandBuffer");
        void *p_rst = get_proc(dev, "vkResetCommandBuffer");
        void *p_pipe = get_proc(dev, "vkCmdBindPipeline");
        void *p_pc = get_proc(dev, "vkCmdPushConstants");
        void *p_pd_khr = get_proc(dev, "vkCmdPushDescriptorSetKHR");
        void *p_pd_core = get_proc(dev, "vkCmdPushDescriptorSet");
        void *p_ib = get_proc(dev, "vkCmdBindIndexBuffer");
        void *p_vb = get_proc(dev, "vkCmdBindVertexBuffers");
        void *p_vb2 = get_proc(dev, "vkCmdBindVertexBuffers2");
        void *p_vb2_ext = get_proc(dev, "vkCmdBindVertexBuffers2EXT");
        void *p_sets = get_proc(dev, "vkCmdBindDescriptorSets");

        if (p_beg && p_rst && disp[0x1c8 / 8] == p_beg && disp[0x1d8 / 8] == p_rst) {
            real_vk_begin_cmd = (int32_t (*)(void*, const void*))p_beg;
            real_vk_reset_cmd = (int32_t (*)(void*, uint32_t))p_rst;
            __atomic_store_n(&disp[0x1c8 / 8], (void *)hook_vk_begin_cmd, __ATOMIC_RELEASE);
            __atomic_store_n(&disp[0x1d8 / 8], (void *)hook_vk_reset_cmd, __ATOMIC_RELEASE);
            dedup_hooked = 1;

            if (p_pipe && disp[0x320 / 8] == p_pipe) {
                real_vk_cmd_bind_pipe = (void (*)(void*, uint32_t, uint64_t))p_pipe;
                __atomic_store_n(&disp[0x320 / 8], (void *)hook_vk_cmd_bind_pipe, __ATOMIC_RELEASE);
                dedup_hooked |= 2;
            }
            if (p_pc && disp[0x360 / 8] == p_pc) {
                real_vk_cmd_push_const = (void (*)(void*, uint64_t, uint32_t, uint32_t, uint32_t, const void*))p_pc;
                __atomic_store_n(&disp[0x360 / 8], (void *)hook_vk_cmd_push_const, __ATOMIC_RELEASE);
                dedup_hooked |= 4;
            }
            if (atomic_load_explicit(&vk_dedup_pd_enabled, memory_order_relaxed)) {
                if (p_pd_khr && disp[0xa60 / 8] == p_pd_khr) {
                    real_vk_cmd_push_desc = (void (*)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const DedupVkWriteDesc*))p_pd_khr;
                    __atomic_store_n(&disp[0xa60 / 8], (void *)hook_vk_cmd_push_desc, __ATOMIC_RELEASE);
                    dedup_hooked |= 8;
                }
                if (p_pd_core && disp[0x6f8 / 8] == p_pd_core) {
                    real_vk_cmd_push_desc_core = (void (*)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const DedupVkWriteDesc*))p_pd_core;
                    if (!real_vk_cmd_push_desc) real_vk_cmd_push_desc = real_vk_cmd_push_desc_core;
                    __atomic_store_n(&disp[0x6f8 / 8], (void *)hook_vk_cmd_push_desc, __ATOMIC_RELEASE);
                    dedup_hooked |= 256;
                }
            }
            if (p_ib && disp[0x3e0 / 8] == p_ib) {
                real_vk_cmd_bind_ib = (void (*)(void*, uint64_t, uint64_t, uint32_t))p_ib;
                __atomic_store_n(&disp[0x3e0 / 8], (void *)hook_vk_cmd_bind_ib, __ATOMIC_RELEASE);
                dedup_hooked |= 16;
            }
            if (p_vb && disp[0x3e8 / 8] == p_vb) {
                real_vk_cmd_bind_vb = (void (*)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*))p_vb;
                __atomic_store_n(&disp[0x3e8 / 8], (void *)hook_vk_cmd_bind_vb, __ATOMIC_RELEASE);
                dedup_hooked |= 32;
            }
            if (p_vb2 && disp[0x668 / 8] == p_vb2) {
                real_vk_cmd_bind_vb2 = (void (*)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*, const uint64_t*, const uint64_t*))p_vb2;
                __atomic_store_n(&disp[0x668 / 8], (void *)hook_vk_cmd_bind_vb2, __ATOMIC_RELEASE);
                dedup_hooked |= 64;
            }
            if (p_vb2_ext && disp[0x1088 / 8] == p_vb2_ext) {
                real_vk_cmd_bind_vb2_ext = (void (*)(void*, uint32_t, uint32_t, const uint64_t*, const uint64_t*, const uint64_t*, const uint64_t*))p_vb2_ext;
                if (!real_vk_cmd_bind_vb2) real_vk_cmd_bind_vb2 = real_vk_cmd_bind_vb2_ext;
                __atomic_store_n(&disp[0x1088 / 8], (void *)hook_vk_cmd_bind_vb2, __ATOMIC_RELEASE);
                dedup_hooked |= 512;
            }
            if (atomic_load_explicit(&vk_dedup_pd_enabled, memory_order_relaxed) && p_sets && disp[0x328 / 8] == p_sets) {
                real_vk_cmd_bind_sets = (void (*)(void*, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t*, uint32_t, const uint32_t*))p_sets;
                __atomic_store_n(&disp[0x328 / 8], (void *)hook_vk_cmd_bind_sets, __ATOMIC_RELEASE);
                dedup_hooked |= 128;
            }
        }
    }

    void *prof_phys = inst ? *(void **)((uint8_t *)inst + 0x18) : NULL;
    uint32_t prof_hooked = prof_install_disp_hooks(dev, prof_phys, disp, get_proc, (uint32_t)uma_hooked);
    atomic_store_explicit(&vk_disp_state, (uma_hooked || dedup_hooked || prof_hooked) ? 2 : -1, memory_order_release);
    fprintf(stderr, "SOP vk_disp: uma=%d dedup_mask=0x%x prof_mask=0x%x\n", uma_hooked, dedup_hooked, prof_hooked);
}

__attribute__((visibility("default"))) void SYM_ENSURE_RES(void *bc, const void *buf, uint64_t b0, uint64_t b1, bool ro) {
    if (!real_ensure_res) return;
    ensure_vk_disp_init_fast(bc);
    if ((atomic_load_explicit(&uma_mode_direct, memory_order_relaxed) ||
         atomic_load_explicit(&uma_mode_verify, memory_order_relaxed)) &&
        atomic_load_explicit(&vk_disp_state, memory_order_relaxed) != -1) {
        uma_rw_wrlock();
        real_ensure_res(bc, buf, b0, b1, ro);
        uma_rw_wrunlock();
        return;
    }
    real_ensure_res(bc, buf, b0, b1, ro);
}

__attribute__((visibility("default"))) void SYM_RT_COPY_BUF(void *rt, const void *src, const void *dst, const void *reg_ptr, size_t reg_cnt) {
    if (tl_dl.active && dst) {
        tl_dl.dst_vk = *(const uint64_t *)((const uint8_t *)dst + 0x30);
        uint8_t *mp = *(uint8_t *const *)((const uint8_t *)dst + 0x10);
        uint64_t msz = *(const uint64_t *)((const uint8_t *)dst + 0x18);
        tl_dl.dst_map = (mp && msz) ? mp : NULL;
        tl_dl.dst_map_sz = msz;
        if (src == tl_dl.buf &&
            atomic_load_explicit(&uma_mode_direct, memory_order_relaxed) &&
            !atomic_load_explicit(&uma_mode_verify, memory_order_relaxed) &&
            reg_ptr && reg_cnt > 0 && reg_cnt <= 64) {
            const UmaVkBufferCopy *regions = (const UmaVkBufferCopy *)reg_ptr;
            uint32_t count = (uint32_t)reg_cnt;
            uint64_t max_end = 0;
            for (uint32_t i = 0; i < count; ++i) {
                uint64_t end = regions[i].dst_off + regions[i].size;
                if (end > max_end) max_end = end;
            }
            if (max_end > 0 && max_end <= (64u * 1024u * 1024u)) {
                int ready = 1;
                if (atomic_load_explicit(&uma_require_done, memory_order_relaxed)) {
                    for (uint32_t i = 0; i < count; ++i) {
                        uint64_t guest_start = tl_dl.buf_cpu + regions[i].src_off;
                        if (!uma_range_write_done(tl_dl.bc, guest_start, regions[i].size)) {
                            ready = 0;
                            break;
                        }
                    }
                }
                if (!ready) {
                    atomic_fetch_add_explicit(&uma_not_ready, 1, memory_order_relaxed);
                } else {
                    uint8_t *stg = (tl_dl.dst_map && max_end <= tl_dl.dst_map_sz)
                                   ? tl_dl.dst_map : uma_lookup_buf_map(tl_dl.dst_vk);
                    if (stg) {
                        int all_ok = 1;
                        for (uint32_t i = 0; i < count; ++i) {
                            uint64_t guest_start = tl_dl.buf_cpu + regions[i].src_off;
                            if (!uma_read_from_backing(tl_dl.bc, guest_start,
                                                       stg + regions[i].dst_off,
                                                       regions[i].size)) {
                                all_ok = 0;
                                break;
                            }
                        }
                        if (all_ok) {
                            atomic_fetch_add_explicit(&uma_copy_matched, 1, memory_order_relaxed);
                            atomic_fetch_add_explicit(&uma_hits, 1, memory_order_relaxed);
                            tl_dl.skip_finish = 1;
                            tl_dl.skip_inval = 1;
                            return;
                        }
                        atomic_fetch_add_explicit(&uma_fallbacks, 1, memory_order_relaxed);
                    } else {
                        atomic_fetch_add_explicit(&uma_staging_miss, 1, memory_order_relaxed);
                    }
                }
            }
        }
    }
    real_rt_copy_buf(rt, src, dst, reg_ptr, reg_cnt);
}

__attribute__((visibility("default"))) void SYM_SCHED_FINISH(void *sched) {
    if (tl_dl.active && tl_dl.skip_finish) {
        tl_dl.skip_finish = 0;
        return;
    }
    if (real_sched_finish) real_sched_finish(sched);
}

__attribute__((visibility("default"))) int32_t SYM_VMA_INVAL(void *alloc, void *allocation, uint64_t off, uint64_t sz, int op) {
    if (tl_dl.active && tl_dl.skip_inval) {
        tl_dl.skip_inval = 0;
        return 0;
    }
    return real_vma_inval ? real_vma_inval(alloc, allocation, off, sz, op) : 0;
}

__attribute__((visibility("default"))) void SYM_DOWNLOAD_MEM(void *bc, const void *buf, uint64_t addr, uint64_t size) {
    if (!real_download_mem) return;
    ensure_vk_disp_init_fast(bc);
    uint64_t dl_n = atomic_fetch_add_explicit(&uma_dl_calls, 1, memory_order_relaxed) + 1;
    if (dl_n == 1u || (dl_n % 100u) == 0u) {
        dump_p23_stats();
    }
    if (atomic_load_explicit(&vk_disp_state, memory_order_relaxed) == 2 &&
        (atomic_load_explicit(&uma_mode_direct, memory_order_relaxed) ||
         atomic_load_explicit(&uma_mode_verify, memory_order_relaxed)) &&
        buf && size > 0) {
        tl_dl.active = 1;
        tl_dl.bc = bc;
        tl_dl.buf = buf;
        tl_dl.buf_cpu = *(const uint64_t *)((const uint8_t *)buf + 0x0);
        tl_dl.buf_vk = *(const uint64_t *)((const uint8_t *)buf + 0x30);
        tl_dl.uma_ok = 0;
        tl_dl.skip_vk = 0;
        tl_dl.skip_finish = 0;
        tl_dl.skip_inval = 0;
        tl_dl.dst_vk = 0;
        tl_dl.dst_map = NULL;
        tl_dl.dst_map_sz = 0;
        tl_dl.nslices = 0;
        real_download_mem(bc, buf, addr, size);
        if (tl_dl.uma_ok && tl_dl.dst_vk &&
            atomic_load_explicit(&uma_mode_verify, memory_order_relaxed)) {
            uint8_t *stg = tl_dl.dst_map ? tl_dl.dst_map : uma_lookup_buf_map(tl_dl.dst_vk);
            if (stg) {
                for (uint32_t i = 0; i < tl_dl.nslices; ++i) {
                    const uint8_t *gpu_p = stg + tl_dl.slices[i].dst_off;
                    const uint8_t *uma_p = tl_dl.uma_buf + tl_dl.slices[i].dst_off;
                    uint64_t sz = tl_dl.slices[i].size;
                    if (memcmp(gpu_p, uma_p, (size_t)sz) == 0) {
                        uint64_t ok_n = atomic_fetch_add_explicit(&uma_verify_ok, 1, memory_order_relaxed) + 1;
                        if (ok_n == 1u || (ok_n % 200u) == 0u) {
                            fprintf(stderr, "SOP uma_verify: ok=%llu bad=%llu\n",
                                    (unsigned long long)ok_n,
                                    (unsigned long long)atomic_load_explicit(&uma_verify_bad, memory_order_relaxed));
                        }
                    } else {
                        uint64_t bad_n = atomic_fetch_add_explicit(&uma_verify_bad, 1, memory_order_relaxed) + 1;
                        if (bad_n <= 10u) {
                            fprintf(stderr, "SOP uma_verify MISMATCH #%llu stg addr=0x%llx sz=%llu gpu=%02x%02x%02x%02x uma=%02x%02x%02x%02x\n",
                                    (unsigned long long)bad_n, (unsigned long long)tl_dl.slices[i].guest_start,
                                    (unsigned long long)sz,
                                    gpu_p[0], sz > 1 ? gpu_p[1] : 0, sz > 2 ? gpu_p[2] : 0, sz > 3 ? gpu_p[3] : 0,
                                    uma_p[0], sz > 1 ? uma_p[1] : 0, sz > 2 ? uma_p[2] : 0, sz > 3 ? uma_p[3] : 0);
                        }
                    }
                }
            } else {
                atomic_fetch_add_explicit(&uma_staging_miss, 1, memory_order_relaxed);
            }
        }
        tl_dl.skip_finish = 0;
        tl_dl.skip_inval = 0;
        tl_dl.active = 0;
        return;
    }
    real_download_mem(bc, buf, addr, size);
}

__attribute__((visibility("default"))) int runtime_memory_write_backing(uintptr_t address, const void *data, uint64_t size) {
    atomic_fetch_add_explicit(&uma_wb_calls, 1, memory_order_relaxed);
    if (tl_dl.active && tl_dl.uma_ok && data && size > 0) {
        const uint8_t *uma_src = NULL;
        for (uint32_t i = 0; i < tl_dl.nslices; ++i) {
            uint64_t s = tl_dl.slices[i].guest_start;
            uint64_t e = s + tl_dl.slices[i].size;
            if ((uint64_t)address >= s && (uint64_t)address + size <= e) {
                uma_src = tl_dl.uma_buf + tl_dl.slices[i].dst_off + ((uint64_t)address - s);
                break;
            }
        }
        if (uma_src) {
            if (atomic_load_explicit(&uma_mode_verify, memory_order_relaxed)) {
                if (memcmp(data, uma_src, (size_t)size) == 0) {
                    uint64_t ok_n = atomic_fetch_add_explicit(&uma_verify_ok, 1, memory_order_relaxed) + 1;
                    if (ok_n == 1u || (ok_n % 100u) == 0) {
                        fprintf(stderr, "SOP uma_verify: ok=%llu bad=%llu\n",
                                (unsigned long long)ok_n,
                                (unsigned long long)atomic_load_explicit(&uma_verify_bad, memory_order_relaxed));
                    }
                } else {
                    uint64_t bad_n = atomic_fetch_add_explicit(&uma_verify_bad, 1, memory_order_relaxed) + 1;
                    if (bad_n <= 10u) {
                        fprintf(stderr, "SOP uma_verify MISMATCH #%llu addr=0x%llx sz=%llu gpu=%02x%02x%02x%02x uma=%02x%02x%02x%02x\n",
                                (unsigned long long)bad_n, (unsigned long long)address, (unsigned long long)size,
                                ((const uint8_t *)data)[0], size > 1 ? ((const uint8_t *)data)[1] : 0,
                                size > 2 ? ((const uint8_t *)data)[2] : 0, size > 3 ? ((const uint8_t *)data)[3] : 0,
                                uma_src[0], size > 1 ? uma_src[1] : 0, size > 2 ? uma_src[2] : 0, size > 3 ? uma_src[3] : 0);
                    }
                }
                return orig_runtime_memory_write_backing(address, data, size);
            }
            if (tl_dl.skip_vk) {
                return orig_runtime_memory_write_backing(address, uma_src, size);
            }
        }
    }
    return orig_runtime_memory_write_backing(address, data, size);
}


typedef struct {
    void     *tc;
    uint64_t  w0;
    uint64_t  w1;
    uint64_t  bc;
    uint64_t  vk_sampler;
    uint64_t  map_size;
    uint32_t  lod_bits;
    uint8_t   unnorm;
} SamplerTlsSlot;

#define SAMPLER_TLS_SLOTS 256u
#define SAMPLER_TLS_MASK  (SAMPLER_TLS_SLOTS - 1u)
static _Thread_local SamplerTlsSlot sampler_tls[SAMPLER_TLS_SLOTS];

__attribute__((visibility("default")))
uint64_t SYM_GET_SAMPLER(void *tc, const void *sampler, uint64_t border_color, uint32_t unnorm, float lod_bias) {
    if (__builtin_expect(!real_get_sampler, 0)) {
        real_get_sampler = dlsym(RTLD_NEXT, S(SYM_GET_SAMPLER));
    }
    if (__builtin_expect(tc && sampler && real_get_sampler, 1)) {
        uint64_t w0, w1;
        memcpy(&w0, sampler, 8);
        memcpy(&w1, (const uint8_t *)sampler + 8, 8);
        uint32_t lod_bits;
        memcpy(&lod_bits, &lod_bias, 4);
        uint8_t un = (uint8_t)(unnorm & 1u);
        uint64_t map_size = *(const uint64_t *)((const uint8_t *)tc + 0x8300u);
        uint64_t gc_thresh = *(const uint64_t *)((const uint8_t *)tc + 0x8590u);
        uint64_t h = (w0 ^ (w1 * UINT64_C(0x9e3779b97f4a7c15)) ^
                      ((uint64_t)lod_bits << 1) ^ un ^ (border_color * UINT64_C(0xbf58476d1ce4e5b9)));
        h ^= h >> 30;
        h *= UINT64_C(0xbf58476d1ce4e5b9);
        SamplerTlsSlot *slot = &sampler_tls[(h >> 32) & SAMPLER_TLS_MASK];
        if (__builtin_expect(map_size > 0 && map_size < gc_thresh &&
                             slot->vk_sampler != 0 &&
                             slot->map_size == map_size &&
                             slot->tc == tc &&
                             slot->w0 == w0 && slot->w1 == w1 &&
                             slot->bc == border_color &&
                             slot->lod_bits == lod_bits &&
                             slot->unnorm == un, 1)) {
            return slot->vk_sampler;
        }
        uint64_t res = real_get_sampler(tc, sampler, border_color, unnorm, lod_bias);
        uint64_t new_size = *(const uint64_t *)((const uint8_t *)tc + 0x8300u);
        if (res != 0 && new_size > 0 && new_size < gc_thresh) {
            slot->tc = tc;
            slot->w0 = w0;
            slot->w1 = w1;
            slot->bc = border_color;
            slot->vk_sampler = res;
            slot->map_size = new_size;
            slot->lod_bits = lod_bits;
            slot->unnorm = un;
        }
        return res;
    }
    return real_get_sampler ? real_get_sampler(tc, sampler, border_color, unnorm, lod_bias) : 0;
}


static inline bool srt_ptr_readable(const uint32_t *base, uint32_t idx, uint32_t nwords, const uint32_t *in_regs) {
    if (base == in_regs) return idx + nwords <= 64u;
    uintptr_t a = (uintptr_t)base;
    if (__builtin_expect((a & 3u) != 0 || a < UINT64_C(0x100000000) || a >= UINT64_C(0x4000000000), 0))
        return false;
    return idx <= 0x4000u && (a + ((uintptr_t)(idx + nwords) << 2)) < UINT64_C(0x4000000000);
}

__attribute__((visibility("default")))
void SYM_RUN_SRT(const uint32_t *prog, const uint32_t *in_regs, uint32_t *out) {
    if (__builtin_expect(!real_run_srt, 0)) {
        real_run_srt = dlsym(RTLD_NEXT, S(SYM_RUN_SRT));
    }
    if (__builtin_expect(!prog || !in_regs || !out || !real_run_srt, 0)) {
        if (real_run_srt) real_run_srt(prog, in_regs, out);
        return;
    }
    uint32_t pc = 1;
    const uint32_t *cur = in_regs;
    const uint32_t *ptr_stk[32];
    uint32_t val_stk[128];
    uint32_t ptr_sp = 0;
    uint32_t val_sp = 0;

    for (;;) {
        uint32_t op = prog[pc] & 0x7fffffffu;
        if (op == 0u) return;
        switch (op) {
        case 1u: {
            if (ptr_sp >= 32u) { real_run_srt(prog, in_regs, out); return; }
            uint32_t idx = prog[pc + 1u];
            if (!srt_ptr_readable(cur, idx, 2u, in_regs)) { real_run_srt(prog, in_regs, out); return; }
            uint64_t raw = 0;
            memcpy(&raw, cur + idx, 8);
            ptr_stk[ptr_sp++] = cur;
            cur = (const uint32_t *)(uintptr_t)(raw & UINT64_C(0xffffffffffff));
            pc += 2u;
            break;
        }
        case 2u: {
            if (ptr_sp >= 32u || val_sp == 0u) { real_run_srt(prog, in_regs, out); return; }
            uint32_t idx = val_stk[--val_sp];
            if (!srt_ptr_readable(cur, idx, 2u, in_regs)) { real_run_srt(prog, in_regs, out); return; }
            uint64_t raw = 0;
            memcpy(&raw, cur + idx, 8);
            ptr_stk[ptr_sp++] = cur;
            cur = (const uint32_t *)(uintptr_t)(raw & UINT64_C(0xffffffffffff));
            pc += 1u;
            break;
        }
        case 3u:
            if (ptr_sp == 0u) { real_run_srt(prog, in_regs, out); return; }
            cur = ptr_stk[--ptr_sp];
            pc += 1u;
            break;
        case 4u: {
            uint32_t idx = prog[pc + 1u];
            if (!srt_ptr_readable(cur, idx, 1u, in_regs)) { real_run_srt(prog, in_regs, out); return; }
            out[prog[pc + 2u]] = cur[idx];
            pc += 3u;
            break;
        }
        case 5u: {
            if (val_sp == 0u) { real_run_srt(prog, in_regs, out); return; }
            uint32_t idx = val_stk[--val_sp];
            if (!srt_ptr_readable(cur, idx, 1u, in_regs)) { real_run_srt(prog, in_regs, out); return; }
            out[prog[pc + 1u]] = cur[idx];
            pc += 2u;
            break;
        }
        case 6u:
        case 7u:
            if (val_sp >= 128u) { real_run_srt(prog, in_regs, out); return; }
            val_stk[val_sp++] = out[prog[pc + 1u]];
            pc += 2u;
            break;
        case 8u:
            if (val_sp >= 128u) { real_run_srt(prog, in_regs, out); return; }
            val_stk[val_sp++] = prog[pc + 1u];
            pc += 2u;
            break;
        case 9u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] += b; pc += 1u; break; }
        case 10u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] -= b; pc += 1u; break; }
        case 11u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] *= b; pc += 1u; break; }
        case 12u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] <<= (b & 31u); pc += 1u; break; }
        case 13u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] >>= (b & 31u); pc += 1u; break; }
        case 14u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] &= b; pc += 1u; break; }
        case 15u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] |= b; pc += 1u; break; }
        case 16u: { uint32_t b = val_stk[--val_sp]; val_stk[val_sp - 1u] ^= b; pc += 1u; break; }
        case 17u: { val_stk[val_sp - 1u] = ~val_stk[val_sp - 1u]; pc += 1u; break; }
        case 18u: { uint32_t b = val_stk[--val_sp]; uint32_t a = val_stk[val_sp - 1u]; val_stk[val_sp - 1u] = a < b ? a : b; pc += 1u; break; }
        case 19u: { uint32_t b = val_stk[--val_sp]; uint32_t a = val_stk[val_sp - 1u]; val_stk[val_sp - 1u] = a > b ? a : b; pc += 1u; break; }
        case 20u: {
            uint32_t w = val_stk[--val_sp];
            uint32_t s = val_stk[--val_sp];
            uint32_t v = val_stk[--val_sp];
            uint32_t mask = (~0u) << (w & 31u);
            val_stk[val_sp++] = (v >> (s & 31u)) & ~mask;
            pc += 1u;
            break;
        }
        default:
            real_run_srt(prog, in_regs, out);
            return;
        }
    }
}
