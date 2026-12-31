#include <stdint.h>
#define _GNU_SOURCE
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int AHardwareBuffer_allocate(const AHardwareBuffer_Desc *desc, AHardwareBuffer **outBuffer) {
    static int (*real_alloc)(const AHardwareBuffer_Desc *, AHardwareBuffer **) = NULL;
    if (!real_alloc) real_alloc = dlsym(RTLD_NEXT, "AHardwareBuffer_allocate");
    AHardwareBuffer_Desc copy = *desc;
    if (getenv("BB_FORCE_CPU_READ")) copy.usage |= AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
    int r = real_alloc(&copy, outBuffer);
    static int logged = 0;
    if (logged < 4) {
        logged++;
        fprintf(stderr, "cap_hook: AHB_alloc %ux%u fmt=%u usage=0x%llx->0x%llx r=%d\n",
                desc->width, desc->height, desc->format,
                (unsigned long long)desc->usage, (unsigned long long)copy.usage, r);
    }
    return r;
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    static int (*real_connect)(int, const struct sockaddr *, socklen_t) = NULL;
    if (!real_connect) real_connect = dlsym(RTLD_NEXT, "connect");
    const char *fdenv = getenv("BB_PRESENT_FD");
    const char *psock = getenv("BB_PRESENT_SOCKET");
    if (fdenv && psock && addr && addr->sa_family == AF_UNIX) {
        const struct sockaddr_un *un = (const struct sockaddr_un *)addr;
        if (!strcmp(un->sun_path, psock)) {
            int target = atoi(fdenv);
            if (target >= 0 && dup2(target, sockfd) >= 0) {
                unsetenv("BB_PRESENT_FD");
                return 0;
            }
        }
    }
    return real_connect(sockfd, addr, addrlen);
}

// Fix CopyImageWithBuffer assertion when dst/src layers or levels differ (matches SanitizeCopyLayers in CopyImage)
void _ZN6Vulkan7Runtime19CopyImageWithBufferEPN9VideoCore5ImageES3_PKNS1_6BufferEm(
    void *rt, uint8_t *dst, uint8_t *src, const void *buf, size_t offset) {
    typedef void (*fn_t)(void*, uint8_t*, uint8_t*, const void*, size_t);
    static fn_t real_fn = NULL;
    if (!real_fn) {
        real_fn = (fn_t)dlsym(RTLD_NEXT, "_ZN6Vulkan7Runtime19CopyImageWithBufferEPN9VideoCore5ImageES3_PKNS1_6BufferEm");
    }
    uint32_t *d_lev = (uint32_t *)(dst + 0xa0);
    uint32_t *d_lay = (uint32_t *)(dst + 0xa4);
    uint32_t *s_lev = (uint32_t *)(src + 0xa0);
    uint32_t *s_lay = (uint32_t *)(src + 0xa4);
    uint32_t od_lev = *d_lev, od_lay = *d_lay, os_lev = *s_lev, os_lay = *s_lay;
    uint32_t min_lay = od_lay < os_lay ? od_lay : os_lay;
    uint32_t min_lev = od_lev < os_lev ? od_lev : os_lev;
    if (od_lay != os_lay || min_lev != 1) {
        static int logged = 0;
        if (logged < 8) {
            logged++;
            fprintf(stderr, "cap_hook: CopyImageWithBuffer clamp dst=(%u,%u) src=(%u,%u) -> layers=%u levels=1\n",
                    od_lev, od_lay, os_lev, os_lay, min_lay);
        }
        *d_lay = min_lay;
        *s_lay = min_lay;
        if (min_lev != 1) { *d_lev = 1; *s_lev = 1; }
        real_fn(rt, dst, src, buf, offset);
        *d_lev = od_lev; *d_lay = od_lay; *s_lev = os_lev; *s_lay = os_lay;
        return;
    }
    real_fn(rt, dst, src, buf, offset);
}

// Inspect all S_GETPC_B64 / S_SETPC_B64 and instructions around mismatch
void _ZN6Shader3Gcn3CFG10EmitLabelsEv(void *cfg) {
    typedef void (*fn_t)(void*);
    static fn_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_t)dlsym(RTLD_NEXT, "_ZN6Shader3Gcn3CFG10EmitLabelsEv");
    uint8_t *insts = *(uint8_t **)((uint8_t *)cfg + 0x8);
    size_t count = *(size_t *)((uint8_t *)cfg + 0x10);
    uint32_t *pcs = *(uint32_t **)((uint8_t *)cfg + 0x18);
    // Walk PCs manually just to compute PC[i] since EmitLabels populates pcs[] as it loops!
    for (size_t i = 0; i < count; i++) {
        uint8_t *in = insts + i * 0x148;
        uint32_t op = *(uint32_t *)(in + 0x0);
        if (op == 0x63) {
            int ok = 0;
            if (i >= 3) {
                uint8_t *i3 = insts + (i - 3) * 0x148, *i2 = insts + (i - 2) * 0x148;
                if (*(uint32_t *)i3 == 0x62 && *(uint32_t *)i2 <= 1 &&
                    *(uint32_t *)(i3 + 0x110) == *(uint32_t *)(in + 0x50) &&
                    *(uint32_t *)(i2 + 0x110) == *(uint32_t *)(in + 0x50) &&
                    *(uint32_t *)(i2 + 0x1c) >= 2 && *(uint32_t *)(i2 + 0x54) == 0xff) ok = 1;
            }
            if (!ok) {
                fprintf(stderr, "cap_hook: shader count=%zu S_SETPC_B64 at idx=%zu\n", count, i);
                {
                    char path[200]; snprintf(path,sizeof(path),"/data/local/tmp/sop-aot100/logs/setpc-%zu.bin",count); FILE *dump=fopen(path,"wb");
                    if (dump) {
                        uint64_t header[3]={count,i,0x148};
                        fwrite(header,sizeof(header),1,dump);
                        fwrite(insts,0x148,count,dump);
                        fclose(dump);
                        fprintf(stderr,"cap_hook: complete GCN instruction dump saved\n");
                    }
                }

                // Print all 0x62/0x63 in this shader
                uint32_t pc = 0;
                for (size_t k = 0; k < count; k++) {
                    uint8_t *ik = insts + k * 0x148;
                    uint32_t kop = *(uint32_t *)(ik + 0x0);
                    uint32_t klen = *(uint32_t *)(ik + 0x18);
                    uint32_t d0 = *(uint32_t *)(ik + 0x110);
                    uint32_t s0c = *(uint32_t *)(ik + 0x50);
                    uint32_t s1f = *(uint32_t *)(ik + 0x54), s1c = *(uint32_t *)(ik + 0x80);
                    if (kop == 0x62 || kop == 0x63 || kop == 0x64 || kop == 0x8b || kop == 0x8c ||
                        (k >= 875 && k <= 920) || (k >= 1150 && k <= 1175) || (pc >= 0x4a20 && pc <= 0x4ab0)) {
                        fprintf(stderr, "  [%zu] pc=0x%x op=0x%x len=%u dst=(f=0x%x,c=0x%x) s0=(f=0x%x,c=0x%x) s1=(f=0x%x,c=0x%x) imm16=0x%x\n",
                                k, pc, kop, klen,
                                *(uint32_t *)(ik + 0x104), d0,
                                *(uint32_t *)(ik + 0x44), s0c,
                                s1f, s1c, *(uint16_t *)(ik + 0x10));
                    }
                    pc += klen;
                }
                break;
            }
        }
    }
    real_fn(cfg);
}
#include <sys/uio.h>
#include <sys/syscall.h>
// The raw shader span is a pair of pointer and size. AArch64's indirect return is in x8,
// which the assembly interposer preserves along with all argument registers.

// Expand table-based jumps in the compute shader family using the renderer's own decoder.
// Fail closed if any instruction, table entry or branch does not match the known pattern.
typedef struct { size_t pos, get, base, load, growth; unsigned index,start,count,reg,offsetreg; int64_t offset[32]; size_t target[32]; } GcnSwitch;
static size_t relocate_word(size_t pos,const GcnSwitch *sw,size_t count) {
    size_t result=pos;
    for(size_t i=0;i<count;i++) if(sw[i].pos<pos) result+=sw[i].growth;
    return result;
}
static size_t expand_switch_family(const uint32_t *code,size_t words,const uint8_t *tail,size_t extra,uint32_t *out,size_t cap) {
    typedef int (*Decode)(void *,const uint32_t **,void *);
    Decode decode=(Decode)dlsym(RTLD_NEXT,"_ZN6Shader3Gcn16GcnDecodeContext20tryDecodeInstructionERNS0_12GcnCodeSliceERNS0_7GcnInstE");
    if(!decode || words>12000) return 0;
    size_t positions[12000], num=0;
    uint32_t opcodes[12000];
    uint8_t boundary[12000]={0};
    _Alignas(16) uint8_t context[0x148]={0}, inst[0x148];
    const uint32_t *slice[2]={code,code+words};
    while(slice[0]<slice[1]) {
        size_t pos=slice[0]-code;
        if(num>=12000 || !decode(context,slice,inst) || slice[0]<=code+pos || slice[0]>slice[1]) return 0;
        positions[num]=pos; memcpy(&opcodes[num],inst,4); boundary[pos]=1; num++;
    }
    GcnSwitch sw[32]; size_t count=0;
    for(size_t i=0;i<num;i++) if(opcodes[i]==0x63) {
        if(i<8 || count==32) return 0;
        size_t g=i-3;
        if(opcodes[g]!=0x62) return 0;
        size_t b=g-1;
        while(b>3 && opcodes[b]!=0x62) b--;
        if(opcodes[b]!=0x62 || b<3 || b+3>=g) return 0;
        GcnSwitch *j=&sw[count];
        j->pos=positions[i]; j->get=positions[g]; j->base=positions[b]; j->load=positions[b+3];
        j->reg=code[j->pos]&255; j->index=code[j->load]&255;
        j->offsetreg=(code[j->load]>>15)&127;
        if((code[j->load]&0xffc00000)!=0xc0400000 || j->reg>100 || j->index>103 || j->offsetreg>100) return 0;
        if(code[j->get+1]!=(0x80000000+(j->offsetreg<<8)+(j->reg<<16)+j->reg) || code[j->get+2]!=(0x82000000+((j->offsetreg+1)<<8)+((j->reg+1)<<16)+j->reg+1)) return 0;
        j->start=0; j->count=0;
        int saw_shift=0;
        for(size_t k=b;k>0 && b-k<25;) {
            size_t cp=positions[--k]; uint32_t w=code[cp];
            if(w==(0x8000ff00|(j->index<<16)|j->index)) { if(saw_shift) return 0; j->start=code[cp+1]; }
            if(w==(0x8f008300|(j->index<<16)|j->index)) saw_shift=1;
            if(saw_shift && (w&0xffff0000)==(0x83800000|(j->index<<16))) {
                j->count=((w>>8)&255)-127; break;
            }
        }
        if(j->count<2 || j->count>32) return 0;
        size_t table=(j->base+1)*4+code[j->base+2]+j->start;
        if(table<words*4 || table-words*4+j->count*8>extra) return 0;
        memcpy(j->offset,tail+table-words*4,j->count*8);
        for(unsigned k=0;k<j->count;k++) {
            int64_t target=(j->get+1)*4+j->offset[k];
            if(target<0 || target>=(int64_t)words*4 || (target&3) || !boundary[target/4]) return 0;
            j->target[k]=target/4;
        }
        j->growth=(j->count-1)*12+8; count++;
    }
    if(!count) return 0;
    size_t total=relocate_word(words,sw,count);
    if(total>cap) return 0;
    // Copy the original instructions with relocation of direct branches.
    for(size_t i=0;i<num;i++) {
        size_t pos=positions[i], newpos=relocate_word(pos,sw,count), len=(i+1<num?positions[i+1]:words)-pos;
        memcpy(out+newpos,code+pos,len*4);
        uint32_t w=code[pos]; unsigned op=(w>>16)&127;
        if((w>>23)==0x17f && (op==2 || (op>=4 && op<=9))) {
            int64_t target=(int64_t)pos+1+(int16_t)w;
            if(target<0 || target>=(int64_t)words || !boundary[target]) return 0;
            int64_t disp=(int64_t)relocate_word(target,sw,count)-newpos-1;
            if(disp<-32768 || disp>32767) return 0;
            out[newpos]=(w&0xffff0000)|((uint16_t)disp);
        }
    }
    // Keep PC-relative constant addresses unchanged, including non-switch loads.
    for(size_t i=0;i<num;i++) if(opcodes[i]==0x62) {
        size_t pos=positions[i], newpos=relocate_word(pos,sw,count);
        unsigned r=(code[pos]>>16)&127;
        if(pos+3<words && code[pos+1]==(0x800000ff|(r<<16)|(r<<8)) &&
           code[pos+3]==(0x82000080|((r+1)<<16)|((r+1)<<8))) {
            int64_t adj=(int64_t)code[pos+2]-(newpos-pos)*4;
            out[newpos+2]=(uint32_t)adj;
            if(adj<0) out[newpos+3]=(out[newpos+3]&0xffffff00)|0xc1;
        }
    }
    for(size_t i=0;i<count;i++) {
        GcnSwitch *j=&sw[i];
        size_t pos=relocate_word(j->pos,sw,count), get=relocate_word(j->get,sw,count);
        out[relocate_word(j->load,sw,count)]=0xbf800000;
        out[get+1]=out[get+2]=0xbf800000;
        unsigned order[32];
        for(unsigned k=0;k<j->count;k++) { unsigned n=k; while(n && j->target[order[n-1]]>j->target[k]) { order[n]=order[n-1]; n--; } order[n]=k; }
        size_t n=pos;
        for(unsigned k=0;k<j->count;k++) {
            unsigned v=order[k];
            if(k+1<j->count) {out[n++]=0xbf06ff00|j->index; out[n++]=j->start+v*8; out[n++]=0xbf840009;}
            int64_t off=j->offset[v], adj=off-(get-j->get)*4;
            out[n++]=0xbe8003ff|(j->offsetreg<<16); out[n++]=(uint32_t)off;
            out[n++]=0xbe8003ff|((j->offsetreg+1)<<16); out[n++]=(uint32_t)((uint64_t)off>>32);
            out[n++]=0x8000ff00|(j->reg<<16)|j->reg; out[n++]=(uint32_t)adj;
            out[n++]=0x8200ff00|((j->reg+1)<<16)|(j->reg+1); out[n++]=(uint32_t)((uint64_t)adj>>32);
            int64_t disp=(int64_t)relocate_word(j->target[v],sw,count)-n-1;
            if(disp<-32768 || disp>32767) return 0;
            out[n++]=0xbf820000|(uint16_t)disp;
        }
        if(n!=pos+j->growth+1) return 0;
    }
    fprintf(stderr,"cap_hook: expanded %zu GCN switch tables (%zu words)\n",count,total);
    return total;
}
void *capture_translate(uint64_t **saved_span) {
    const uint64_t *span=*saved_span;
    const uint32_t *code=(const uint32_t *)(uintptr_t)span[0];
    size_t words=span[1];
    int has_switch=0;
    if(code && words>=128 && words<=12000) for(size_t i=3;i<words;i++)
        if((code[i]&0xffffff00)==0xbe802000 && (code[i-3]&0xff80ffff)==0xbe801f00) {has_switch=1; break;}
    if (code && has_switch) {
        uint8_t raw[0x2000];
        struct iovec dst={raw,sizeof(raw)},src={(void *)(code+words),sizeof(raw)};
        ssize_t extra=syscall(SYS_process_vm_readv,getpid(),&dst,1,&src,1,0);
        char path[200];
        snprintf(path,sizeof(path),"/data/local/tmp/sop-aot100/logs/setpc-raw-words-%zu.bin",words);
        FILE *f=fopen(path,"wb");
        if(f){uint64_t head[3]={(uintptr_t)code,words,extra>0?(uint64_t)extra:0}; fwrite(head,sizeof(head),1,f); fwrite(code,4,words,f); if(extra>0)fwrite(raw,1,extra,f); fclose(f);}
        fprintf(stderr,"cap_hook: raw shader %p (%zu words), %zd trailing bytes\n",(void *)code,words,extra);
        if (extra>0 && words!=0x49f4/4) {
            static _Thread_local uint32_t family[20000];
            static _Thread_local uint64_t family_span[2];
            size_t n=expand_switch_family(code,words,raw,extra,family,20000);
            if(n) {family_span[0]=(uintptr_t)family; family_span[1]=n; *saved_span=family_span;}
        }
        // This shader uses a PC-relative, 20-entry constant jump table. Replace its
        // indirect jump with equivalent structured branches, preserving scalar results.
        if (words==0x49f4/4 && extra >= 0x250 && code[0x11d4/4]==0xc046180e &&
            code[0x11e4/4]==0xbe921f00 && code[0x11f0/4]==0xbe802012) {
            static _Thread_local uint32_t patched[0x49f4/4+256];
            static _Thread_local uint64_t patched_span[2];
            const char *ip=getenv("BB_SETPC_INLINE"); FILE *replacement=fopen((ip&&*ip)?ip:"/data/local/tmp/sop-aot100/setpc-inline.bin","rb");
            if(replacement) {
                size_t n=fread(patched,4,sizeof(patched)/4,replacement);
                fclose(replacement);
                if(n==4929) {
                    patched_span[0]=(uintptr_t)patched;
                    patched_span[1]=n;
                    *saved_span=patched_span;
                    fprintf(stderr,"cap_hook: inline GCN switch, %zu words\n",n);
                }
            }
        }

    }
    return dlsym(RTLD_NEXT,"_ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE");
}


// Frame capture assumes a Bloodborne frame ends at each display-target pass.
// SOP writes the display target multiple times. Extend only the diagnostic
// capture, leaving the renderer's actual image metadata and commands untouched.
void _ZN6Vulkan12FrameCapture9BeginPassEPKPKN9VideoCore9ImageInfoEjS4_(const void *const *colors, unsigned count, const void *depth) {
    typedef void (*Begin)(const void *const *,unsigned,const void *);
    typedef int (*IsDisplay)(uint64_t);
    static Begin real;
    static IsDisplay is_display;
    static unsigned *state;
    static unsigned calls;
    if(!real) {
        real=(Begin)dlsym(RTLD_NEXT,"_ZN6Vulkan12FrameCapture9BeginPassEPKPKN9VideoCore9ImageInfoEjS4_");
        is_display=(IsDisplay)dlsym(RTLD_NEXT,"_ZN6Vulkan12FrameCapture15IsDisplayBufferEm");
        state=(unsigned *)dlsym(RTLD_NEXT,"_ZN6Vulkan12FrameCapture5stateE");
    }
    if(!state || !is_display || count>8) { real(colors,count,depth); return; }
    unsigned current=__atomic_load_n(state,__ATOMIC_RELAXED);
    if(current!=2) calls=0;
    if(current==2 && calls++<3500) {
        const void *replacement[8];
        _Alignas(16) uint8_t copies[8][0x168];
        for(unsigned i=0;i<count;i++) {
            replacement[i]=colors[i];
            if(colors[i]) {
                uint64_t address; memcpy(&address,(const uint8_t *)colors[i]+0x160,8);
                if(is_display(address)) {
                    memcpy(copies[i],colors[i],sizeof(copies[i]));
                    address|=1; memcpy(copies[i]+0x160,&address,8);
                    replacement[i]=copies[i];
                }
            }
        }
        real(replacement,count,depth);
    } else real(colors,count,depth);
}


#include "pointcoord_fix.h"
#include "shader_fixes_faithful.h"
#include "local_old12a2a9eb.h"
#include "local_new12a2a9eb.h"
#include "local_old2bea2847.h"
#include "local_new2bea2847.h"
static const ShaderFix blend_on[]={{"12a2a9eb",6161,UINT64_C(3952277190250015054),new12a2a9eb,sizeof(new12a2a9eb)},
{"2bea2847",8453,UINT64_C(9544589661598169642),new2bea2847,sizeof(new2bea2847)},
};
static const ShaderFix blend_off[]={{"12a2a9eb",6496,UINT64_C(8658197821669976239),old12a2a9eb,sizeof(old12a2a9eb)},
{"2bea2847",8788,UINT64_C(11350496814819429132),old2bea2847,sizeof(old2bea2847)},
};

#include "local_crystal.h"

// Match the unmodified SPIR-V byte-for-byte by fingerprint. The renderer's
// CompileSPV entry takes the span, VkDevice and source-location pointer by value.
uintptr_t _ZN6Vulkan10CompileSPVENSt6__ndk14spanIKjLm18446744073709551615EEEN2vk6DeviceENS0_15source_locationE(
    const uint32_t *words, size_t count, uintptr_t device, uintptr_t location) {
    typedef uintptr_t (*Compile)(const uint32_t*, size_t, uintptr_t, uintptr_t);
    static Compile real;
    if(!real) real=(Compile)dlsym(RTLD_NEXT,"_ZN6Vulkan10CompileSPVENSt6__ndk14spanIKjLm18446744073709551615EEEN2vk6DeviceENS0_15source_locationE");
    for(size_t i=0;i<sizeof(fixes)/sizeof(*fixes);i++) {
        const ShaderFix *fix=&fixes[i];
        if(!matches(fix,words,count)) continue;
        words=fix->fixed;
        count=fix->size/4;
        fprintf(stderr,"cap_hook: applied shader %s\n",fix->key);
        break;
    }
    static const ShaderFix prior={"55bec1a6",4993u,UINT64_C(2460025506915447966),safe55_words,sizeof(safe55_words)};
    if(words && matches(&prior,words,count)){words=safe55_words;count=sizeof(safe55_words)/4;}
    if(count==sizeof(safe55_words)/4 && words && !memcmp(words,safe55_words,sizeof(safe55_words))){
        const char *mode=getenv("SOP_HDR_NEIGHBORS");
        if(mode && *mode=='1'){
            words=crystal;count=sizeof(crystal)/4;
            fprintf(stderr,"SOP HDR neighbor recovery active 55bec1a6\n");
        }
    }
    const char *blend=getenv("SOP_SHADOW_BLEND");
    if(blend && *blend=='1') for(int i=0;i<2;i++){
        const ShaderFix *f=&blend_on[i];
        if(matches(f,words,count)){
            words=f->fixed;count=f->size/4;
            fprintf(stderr,"SOP shadow blend %s\n",f->key);
            break;
        }
    }
    return real(words,count,device,location);
}

static void repair_cache(const char *home,const ShaderFix *fix) {
    char path[1024], temp[1060];
    if(snprintf(path,sizeof(path),"%s/cache/CUSA29578-arm64/0x00000000%s_0.spv",home,fix->key)>=(int)sizeof(path)) return;
    FILE *f=fopen(path,"rb");
    if(!f) return;
    size_t size=fix->words*4;
    void *data=malloc(size);
    int valid=data && fread(data,1,size,f)==size && fgetc(f)==EOF && !ferror(f) && matches(fix,data,fix->words);
    fclose(f);
    free(data);
    if(!valid) return;
    snprintf(temp,sizeof(temp),"%s.XXXXXX",path);
    int fd=mkstemp(temp);
    if(fd<0) return;
    f=fdopen(fd,"wb");
    if(!f) {close(fd); unlink(temp); return;}
    int ok=fwrite(fix->fixed,1,fix->size,f)==fix->size;
    if(fclose(f)!=0) ok=0;
    if(ok && rename(temp,path)==0) fprintf(stderr,"cap_hook: repaired cached shader %s\n",fix->key);
    else unlink(temp);
}
__attribute__((constructor)) static void patch_shader_cache(void) {
    const char *home=getenv("HOME");
    if(!home) return;
#if 1
    // Only undo the exact adaptive file installed by the previous APK.
    // The original tone mapper is not registered in the CompileSPV hook.
    static const ShaderFix rollback={"55bec1a6",Srollback_WORDS,Srollback_HASH,srollback,sizeof(srollback)};
    repair_cache(home,&rollback);
#endif
    for(size_t i=0;i<sizeof(fixes)/sizeof(*fixes);i++) repair_cache(home,&fixes[i]);
    // The experimental 0.3.2 module has its own fingerprint. Normalize
    // that cache to the AG guard before selecting the current revision.
    static const ShaderFix previous={"55bec1a6",4993u,UINT64_C(2460025506915447966),safe55_words,sizeof(safe55_words)};
    repair_cache(home,&previous);
    static const ShaderFix on={"55bec1a6",sizeof(safe55_words)/4,UINT64_C(9777397707767288969),crystal,sizeof(crystal)};
    static const ShaderFix undo={"55bec1a6",sizeof(crystal)/4,UINT64_C(7910557438597188228),safe55_words,sizeof(safe55_words)};
    const char *mode=getenv("SOP_HDR_NEIGHBORS");
    repair_cache(home,mode&&mode[0]=='1'?&on:&undo);
    const char *blend=getenv("SOP_SHADOW_BLEND");
    for(int i=0;i<2;i++)
        repair_cache(home,(blend&&*blend=='1')?&blend_on[i]:&blend_off[i]);
}
