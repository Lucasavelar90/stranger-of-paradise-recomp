"""Optional HDR repair for invalid components only. Switch prewarmed and fresh modules together using exact file fingerprints."""
import hashlib,re,zipfile
from native import APK,OUT,ROOT,BIN,SDK,execute,swap,HERE
AG=APK/'out-faithful-gfx'
TOOLS=SDK/'ndk/28.2.13676358/shader-tools/windows-x86_64'
from hdr_repair import CONST, repair, finish
def variant():
    src=(AG/'55bec1a6-nanguard.spvasm').read_text()
    consts="""%dx = OpConstant %i32_id 1
%dn = OpConstant %i32_id -1
%dz = OpConstant %i32_id 0
%d0 = OpConstantComposite %i32vec2_id %dx %dz
%d1 = OpConstantComposite %i32vec2_id %dn %dz
%d2 = OpConstantComposite %i32vec2_id %dz %dx
%d3 = OpConstantComposite %i32vec2_id %dz %dn
"""+CONST
    src=swap(src,'%73 = OpFunction',consts+'%73 = OpFunction')
    for center,block in [(187,78),(375,86),(469,92)]:
        prefix='c'+str(center)+'_'
        oldline=next(line for line in src.splitlines() if f'%{center} = OpImageSampleExplicitLod' in line)
        # Splitting a basic block changes its predecessor at the next merge.
        src=re.sub(r'(^.*OpPhi .* )%'+str(block)+r'(?= |$)',r'\1%'+prefix+'end',src,flags=re.M)
        new=oldline.replace('%'+str(center)+' =','%'+prefix+'raw =')+'\n'
        bind=f"%_sampler = OpSampledImage %61 %{center-3} %{center-2}\n"
        read=lambda j:f"%_p{j} = OpImageSampleExplicitLod %f32vec4_id %_sampler %{center-4} Lod|ConstOffset %f32_id_0 %d{j}\n"
        new+=repair(prefix,f'%{block}',f'%{center}',read,bind)
        src=swap(src,oldline,new)
    return finish(src,swap)
def build_crystal():
    OUT.mkdir(exist_ok=True)
    orig=(AG/'55bec1a6-nanguard.spv').read_bytes()
    assert hashlib.sha256(orig).hexdigest()=='c781ebc7208f048039d86818af50d2cb206e74849cdefaed14466bfa163e8d95'
    with zipfile.ZipFile(APK/'out-fps15-fix/SOP-Recomp-poc.apk') as base:
        assert base.read('lib/arm64-v8a/libcap_hook_apk.so')==(AG/'hook.so').read_bytes()
    asm=OUT/'crystal.spvasm'
    asm.write_text(variant())
    spv=OUT/'crystal.spv'
    execute(TOOLS/'spirv-as.exe','--target-env','vulkan1.3',asm,'-o',spv)
    execute(TOOLS/'spirv-val.exe','--target-env','vulkan1.3',spv)
    data=spv.read_bytes()
    array='static const uint32_t crystal[]={'+','.join(hex(int.from_bytes(data[i:i+4],'little'))for i in range(0,len(data),4))+'};\n'
    text=(AG/'hook.c').read_text()
    text=swap(text,'#include "shader_fixes_faithful.h"','#include "shader_fixes_faithful.h"\n'+array)
    # Select after existing fingerprint/rollback handling so cache and first-run paths agree.
    text=swap(text,'    return real(words,count,device,location);',r'''    static const ShaderFix prior={"55bec1a6",4993u,UINT64_C(2460025506915447966),safe55_words,sizeof(safe55_words)};
    if(words && matches(&prior,words,count)){words=safe55_words;count=sizeof(safe55_words)/4;}
    if(count==sizeof(safe55_words)/4 && words && !memcmp(words,safe55_words,sizeof(safe55_words))){
        const char *mode=getenv("SOP_HDR_NEIGHBORS");
        if(mode && *mode=='1'){
            words=crystal;count=sizeof(crystal)/4;
            fprintf(stderr,"SOP HDR neighbor recovery active 55bec1a6\n");
        }
    }
    return real(words,count,device,location);''')
    def fingerprint(buf):
        h=14695981039346656037
        for byte in buf:h=((h^byte)*1099511628211)&((1<<64)-1)
        return str(h)
    off='    for(size_t i=0;i<sizeof(fixes)/sizeof(*fixes);i++) repair_cache(home,&fixes[i]);'
    text=swap(text,off,off+r'''
    // The experimental 0.3.2 module has its own fingerprint. Normalize
    // that cache to the AG guard before selecting the current revision.
    static const ShaderFix previous={"55bec1a6",4993u,UINT64_C(2460025506915447966),safe55_words,sizeof(safe55_words)};
    repair_cache(home,&previous);
    static const ShaderFix on={"55bec1a6",sizeof(safe55_words)/4,UINT64_C(ONFNV),crystal,sizeof(crystal)};
    static const ShaderFix undo={"55bec1a6",sizeof(crystal)/4,UINT64_C(OFFFNV),safe55_words,sizeof(safe55_words)};
    const char *mode=getenv("SOP_HDR_NEIGHBORS");
    repair_cache(home,mode&&mode[0]=='1'?&on:&undo);'''.replace('ONFNV',fingerprint(orig)).replace('OFFFNV',fingerprint(data)))
    from shadow import install_shadow
    text=install_shadow(text,fingerprint)
    (OUT/'hook.c').write_text(text)
    # Only pair this v5 key filter with the measured renderer ABI.
    with zipfile.ZipFile(APK/'out-fps15-fix/SOP-Recomp-poc.apk') as z:
        assert hashlib.sha256(z.read('lib/arm64-v8a/libbbgpu.so')).hexdigest()=='e7cce130cf5a39a1ce17c18d66465b3025b7d7ece9336e845e9e6dbec0e88acf'
    execute(BIN/'aarch64-linux-android28-clang++.cmd','-std=c++17','-O2','-fPIC','-fvisibility=hidden',
            '-fno-exceptions','-fno-rtti','-Wall','-c',HERE/'burst_cache.cpp','-o',OUT/'burst_cache.o')
    execute(BIN/'aarch64-linux-android28-clang.cmd','-shared','-fPIC','-O2','-Wall','-Wl,-z,max-page-size=16384',
        '-Wl,-soname,libcap_hook_apk.so','-I',AG,'-I',APK/'jni',OUT/'hook.c',ROOT/'cap_hook_translate.S','-ldl','-o',OUT/'libcap_hook_apk.so')
    execute(BIN/'aarch64-linux-android28-clang.cmd','-shared','-fPIC','-Wl,-z,max-page-size=16384',
        '-Wl,-soname,libburst_cache.so',OUT/'burst_cache.o','-Wl,--no-undefined','-lc++_shared','-ldl','-o',OUT/'libburst_cache.so')
    assert orig in (OUT/'libcap_hook_apk.so').read_bytes()
    assert data in (OUT/'libcap_hook_apk.so').read_bytes()
    print('HDR validation PASS',len(data))
if __name__=='__main__':build_crystal()
