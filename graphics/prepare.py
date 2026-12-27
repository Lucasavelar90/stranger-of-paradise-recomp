"""Rebuild the local shader corrections. Inputs and generated files stay private."""
import argparse, os, struct, subprocess
from pathlib import Path
parser=argparse.ArgumentParser()
parser.add_argument("study",type=Path,help="Local study with lighting-spv and cache-scan under sop-100")
parser.add_argument("ndk",type=Path)
args=parser.parse_args()
study=args.study.resolve()
sp=study/'sop-100/lighting-spv'
out=Path(__file__).resolve().parents[1]/'build'/'shaders'
out.mkdir(parents=True,exist_ok=True)
tools=args.ndk.resolve()/'shader-tools/windows-x86_64'
os.chdir(out)
def run(*a):
    subprocess.run([str(x) for x in a], check=True)

def replace(s, a, b):
    assert s.count(a) == 1, a
    return s.replace(a, b)

def fnv1a(b):
    h = 14695981039346656037
    for x in b:
        h = ((h ^ x) * 1099511628211) & 0xffffffffffffffff
    return h

def c_arr(name, blob):
    return f'static const uint32_t {name}[]={{' + ','.join(hex(v) for v, in struct.iter_unpack('<I', blob)) + '};\n'

# 1. Build NaN/Inf-safe 55bec1a6 (0% change on finite >= 0 pixels; maps FP16 glow Inf/NaN -> 65000 white-hot core instead of black hole)
prev_safe55 = (out / '55bec1a6-nanguard.spv').read_bytes() if (out / '55bec1a6-nanguard.spv').exists() else None
src55 = (sp / '55bec1a6.spvasm').read_text()
src55 = replace(src55, '%f32_id_1 = OpConstant %f32_id 1',
                '%f32_id_1 = OpConstant %f32_id 1\n%f32_id_65000 = OpConstant %f32_id 65000')
# Guard scene samples (%188..%190 and %376..%378) BEFORE dither FMax(0, NaN) -> 0.0 (black hole!)
def make_rgb_guard(src_vec, out_ids, pfx):
    r, g, b = out_ids
    return f'''        %{pfx}r0 = OpCompositeExtract %f32_id {src_vec} 0
        %{pfx}g0 = OpCompositeExtract %f32_id {src_vec} 1
        %{pfx}b0 = OpCompositeExtract %f32_id {src_vec} 2
        %{pfx}nr = OpIsNan %bool_id %{pfx}r0
        %{pfx}ir = OpIsInf %bool_id %{pfx}r0
        %{pfx}br = OpLogicalOr %bool_id %{pfx}nr %{pfx}ir
        %{pfx}ra = OpSelect %f32_id %{pfx}br %f32_id_65000 %{pfx}r0
        {r} = OpExtInst %f32_id %234 FMax %f32_id_0 %{pfx}ra
        %{pfx}ng = OpIsNan %bool_id %{pfx}g0
        %{pfx}ig = OpIsInf %bool_id %{pfx}g0
        %{pfx}bg = OpLogicalOr %bool_id %{pfx}ng %{pfx}ig
        %{pfx}ga = OpSelect %f32_id %{pfx}bg %f32_id_65000 %{pfx}g0
        {g} = OpExtInst %f32_id %234 FMax %f32_id_0 %{pfx}ga
        %{pfx}nb = OpIsNan %bool_id %{pfx}b0
        %{pfx}ib = OpIsInf %bool_id %{pfx}b0
        %{pfx}bb = OpLogicalOr %bool_id %{pfx}nb %{pfx}ib
        %{pfx}ba = OpSelect %f32_id %{pfx}bb %f32_id_65000 %{pfx}b0
        {b} = OpExtInst %f32_id %234 FMax %f32_id_0 %{pfx}ba'''

src55 = replace(src55,
                '        %188 = OpCompositeExtract %f32_id %187 0\n'
                '        %189 = OpCompositeExtract %f32_id %187 1\n'
                '        %190 = OpCompositeExtract %f32_id %187 2',
                make_rgb_guard('%187', ('%188', '%189', '%190'), 'sc1_'))
src55 = replace(src55,
                '        %376 = OpCompositeExtract %f32_id %375 0\n'
                '        %377 = OpCompositeExtract %f32_id %375 1\n'
                '        %378 = OpCompositeExtract %f32_id %375 2',
                make_rgb_guard('%375', ('%376', '%377', '%378'), 'sc2_'))
# Prevent Inf * 0.0 = NaN in bloom/lens-dirt combine (%470..%472)
src55 = replace(src55,
                '        %470 = OpCompositeExtract %f32_id %469 0\n'
                '        %471 = OpCompositeExtract %f32_id %469 1\n'
                '        %472 = OpCompositeExtract %f32_id %469 2',
                make_rgb_guard('%469', ('%470', '%471', '%472'), 'blm_'))
guard = '''%nan0 = OpIsNan %bool_id %570
%inf0 = OpIsInf %bool_id %570
%bad0 = OpLogicalOr %bool_id %nan0 %inf0
%s570a = OpSelect %f32_id %bad0 %f32_id_65000 %570
%s570 = OpExtInst %f32_id %234 FMax %f32_id_0 %s570a
%nan1 = OpIsNan %bool_id %571
%inf1 = OpIsInf %bool_id %571
%bad1 = OpLogicalOr %bool_id %nan1 %inf1
%s571a = OpSelect %f32_id %bad1 %f32_id_65000 %571
%s571 = OpExtInst %f32_id %234 FMax %f32_id_0 %s571a
%nan2 = OpIsNan %bool_id %572
%inf2 = OpIsInf %bool_id %572
%bad2 = OpLogicalOr %bool_id %nan2 %inf2
%s572a = OpSelect %f32_id %bad2 %f32_id_65000 %572
%s572 = OpExtInst %f32_id %234 FMax %f32_id_0 %s572a
'''
src55 = replace(src55,
                '        %575 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %570 %f32_id_0_0479959995\n'
                '        %576 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %571 %f32_id_0_0479959995\n'
                '        %577 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %572 %f32_id_0_0479959995',
                guard +
                '        %575 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %s570 %f32_id_0_0479959995\n'
                '        %576 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %s571 %f32_id_0_0479959995\n'
                '        %577 = OpExtInst %f32_id %234 Fma %f32_id_5_55555582 %s572 %f32_id_0_0479959995')
Path('55bec1a6-nanguard.spvasm').write_text(src55)
run(tools / 'spirv-as.exe', '--target-env', 'vulkan1.3', '55bec1a6-nanguard.spvasm', '-o', '55bec1a6-nanguard.spv')
run(tools / 'spirv-val.exe', '--target-env', 'vulkan1.3', '55bec1a6-nanguard.spv')
orig55 = (sp / '55bec1a6.spv').read_bytes()
old_apk55 = (study / 'sop-100/cache-scan/apk-55-old.spv').read_bytes()
safe55 = Path('55bec1a6-nanguard.spv').read_bytes()

# 2. Pure original shaders for automatic rollback of previous hacks (light-limit & native-ae/domain-ae)
orig97 = (sp / '97abdddb_0.spv.original').read_bytes()
lim97_a = (sp / 'arena.spv').read_bytes()
lim97_b = (study / 'sop-100/cache-scan/apk-97.spv').read_bytes()
orig_db17 = (sp / 'db175c88.spv').read_bytes()
nat_db17 = (sp / 'db175c88-native.spv').read_bytes()
orig_5a0e = (sp / '5a0ee3b6.spv').read_bytes()
nat_5a0e = (sp / '5a0ee3b6-native.spv').read_bytes()

# Build shader_fixes_faithful.h
hdr = ''
hdr += c_arr('orig97_words', orig97)
hdr += c_arr('orig_db17_words', orig_db17)
hdr += c_arr('orig_5a0e_words', orig_5a0e)
hdr += c_arr('safe55_words', safe55)

hdr += f'''
#include "render_fixes.h"
#include "native_ae.h"
typedef struct {{
    const char *key;
    size_t words;
    uint64_t fingerprint;
    const uint32_t *fixed;
    size_t size;
}} ShaderFix;
#define FIX(id) {{#id, S##id##_WORDS, S##id##_HASH, s##id, sizeof(s##id)}}
static const ShaderFix fixes[] = {{
    {{"559f4b14", POINTCOORD_ORIGINAL_WORDS, POINTCOORD_ORIGINAL_FNV, pointcoord_fixed_words, sizeof(pointcoord_fixed_words)}},
    FIX(fe10ec6e),
    /* Roll back light-limit variants of 97abdddb -> pure original */
    {{"97abdddb", {len(lim97_a)//4}u, UINT64_C({fnv1a(lim97_a)}), orig97_words, sizeof(orig97_words)}},
    {{"97abdddb", {len(lim97_b)//4}u, UINT64_C({fnv1a(lim97_b)}), orig97_words, sizeof(orig97_words)}},
    /* Roll back native_ae/domain_ae variants of db175c88 & 5a0ee3b6 -> pure original */
    {{"db175c88", {len(nat_db17)//4}u, UINT64_C({fnv1a(nat_db17)}), orig_db17_words, sizeof(orig_db17_words)}},
    {{"5a0ee3b6", {len(nat_5a0e)//4}u, UINT64_C({fnv1a(nat_5a0e)}), orig_5a0e_words, sizeof(orig_5a0e_words)}},
    /* Apply NaN/Inf-only guard to original 55bec1a6 (and upgrade old APK/nanguard cache entries) */
    {{"55bec1a6", {len(orig55)//4}u, UINT64_C({fnv1a(orig55)}), safe55_words, sizeof(safe55_words)}},
    {{"55bec1a6", {len(old_apk55)//4}u, UINT64_C({fnv1a(old_apk55)}), safe55_words, sizeof(safe55_words)}},
    {f'{{"55bec1a6", {len(prev_safe55)//4}u, UINT64_C({fnv1a(prev_safe55)}), safe55_words, sizeof(safe55_words)}},' if prev_safe55 and prev_safe55 != safe55 and prev_safe55 != old_apk55 else ''}
}};
static int matches(const ShaderFix *fix, const void *data, size_t count) {{
    if (!data || count != fix->words) return 0;
    const uint8_t *bytes = data;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < count * 4; i++) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash == fix->fingerprint;
}}
'''
Path('shader_fixes_faithful.h').write_text(hdr)


# Only the local build includes title-derived shader words.
def header(path, key, original, fixed, symbol):
    raw=(sp/original).read_bytes()
    patched=(sp/fixed).read_bytes()
    for file in (original, fixed):
        run(tools / 'spirv-val.exe', '--target-env', 'vulkan1.3', sp/file)
    data=f'#define {key}_WORDS {len(raw)//4}u\n#define {key}_HASH UINT64_C({fnv1a(raw)})\n'
    if key=='POINTCOORD_ORIGINAL':
        data=data.replace('ORIGINAL_HASH','ORIGINAL_FNV')
    Path(path).write_text(data+c_arr(symbol,patched))

header('pointcoord_fix.h','POINTCOORD_ORIGINAL','559f4b14_0.spv','559f4b14_0-fix.spv','pointcoord_fixed_words')
header('render_fixes.h','Sfe10ec6e','fe10ec6e_0.spv.orig','video-uv.spv','sfe10ec6e')
header('native_ae.h','Srollback','adaptive.spv','55bec1a6.spv','srollback')
