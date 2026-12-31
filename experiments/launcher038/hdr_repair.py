"""Generate one SPIR-V routine for both the game and the PC regression test.
Keep the common path free from extra texture fetches. Never search for a hue."""
CONST="""%empty = OpConstantNull %f32vec4_id
%ones = OpConstantComposite %f32vec4_id %f32_id_1 %f32_id_1 %f32_id_1 %f32_id_1
%halfval = OpConstant %f32_id 0.5
%ceiling = OpConstantComposite %f32vec4_id %f32_id_65000 %f32_id_65000 %f32_id_65000 %f32_id_65000
%rgb_only = OpConstantComposite %bvec4_id %rgbyes %rgbyes %rgbyes %rgbno
"""
CONST="%rgbyes = OpConstantTrue %bool_id\n%rgbno = OpConstantFalse %bool_id\n"+CONST

# The surviving components may come from the center or its neighborhood.
# A missing channel with no local support inherits the brightest survivor,
# rather than going to white-hot saturation by itself. Retain AG's white
# highlight only when no channel is known. Alpha is never repaired.
def complete():
    return """%_known = OpSelect %f32vec4_id %_missing %empty %_partial
%_r = OpCompositeExtract %f32_id %_known 0
%_g = OpCompositeExtract %f32_id %_known 1
%_b = OpCompositeExtract %f32_id %_known 2
%_rg = OpExtInst %f32_id %234 FMax %_r %_g
%_rgb = OpExtInst %f32_id %234 FMax %_rg %_b
%_base = OpExtInst %f32_id %234 FMax %_rgb %f32_id_0
%_miss3 = OpVectorShuffle %bvec3_id %_missing %_missing 0 1 2
%_none = OpAll %bool_id %_miss3
%_gray = OpSelect %f32_id %_none %f32_id_65000 %_base
%_neutral = OpCompositeConstruct %f32vec4_id %_gray %_gray %_gray %_gray
%_fixed = OpSelect %f32vec4_id %_missing %_neutral %_partial
"""

def repair(prefix,predecessor,result,read,bind=''):
    s="""%_nan = OpIsNan %bvec4_id %_raw
%_inf = OpIsInf %bvec4_id %_raw
%_invalid = OpLogicalOr %bvec4_id %_nan %_inf
%_bad = OpLogicalAnd %bvec4_id %_invalid %rgb_only
%_repair = OpAny %bool_id %_bad
OpSelectionMerge %_end None
OpBranchConditional %_repair %_try %_end
%_try = OpLabel
"""+bind
    # Drop saturated neighbors *only as estimates*. Never clamp a valid center.
    for i in range(4):
        s+=read(i)+f"""%_finite{i} = OpFOrdLessThan %bvec4_id %_p{i} %ceiling
%_pos{i} = OpFOrdGreaterThanEqual %bvec4_id %_p{i} %empty
%_ok{i} = OpLogicalAnd %bvec4_id %_finite{i} %_pos{i}
%_v{i} = OpSelect %f32vec4_id %_ok{i} %_p{i} %ceiling
"""
    # Sort 4 independently per channel, invalid entries go last. Median of
    # valid values avoids subtracting distant outliers from small HDR values.
    for name,op,a,b in [('l','Min','v0','v1'),('h','Max','v0','v1'),('j','Min','v2','v3'),('k','Max','v2','v3'),
                        ('first','Min','l','j'),('u','Max','l','j'),('v','Min','h','k'),('fourth','Max','h','k'),
                        ('second','Min','u','v'),('third','Max','u','v')]:
        s+=f'%_{name} = OpExtInst %f32vec4_id %234 F{op} %_{a} %_{b}\n'
    s+="""%_okA = OpFOrdLessThan %bvec4_id %_first %ceiling
%_okB = OpFOrdLessThan %bvec4_id %_second %ceiling
%_okC = OpFOrdLessThan %bvec4_id %_third %ceiling
%_okD = OpFOrdLessThan %bvec4_id %_fourth %ceiling
%_low = OpSelect %f32vec4_id %_okC %_second %_first
%_hi2 = OpSelect %f32vec4_id %_okB %_second %_first
%_high = OpSelect %f32vec4_id %_okD %_third %_hi2
%_sum = OpFAdd %f32vec4_id %_low %_high
%_median = OpVectorTimesScalar %f32vec4_id %_sum %halfval
%_partial = OpSelect %f32vec4_id %_bad %_median %_raw
%_absent = OpLogicalNot %bvec4_id %_okA
%_missing = OpLogicalAnd %bvec4_id %_bad %_absent
"""+complete()+f"""OpBranch %_end
%_end = OpLabel
{result} = OpPhi %f32vec4_id %_raw {predecessor} %_fixed %_try"""
    return s.replace('%_','%'+prefix)

def finish(src,swap):
    # All 3 Phi instructions must remain together at the start of this block.
    section=src[src.index('%nan0 = OpIsNan'):src.index('%s572 = OpExtInst')]
    replacement="""%_partial = OpCompositeConstruct %f32vec4_id %570 %571 %572 %f32_id_1
%_nan = OpIsNan %bvec4_id %_partial
%_inf = OpIsInf %bvec4_id %_partial
%_missing = OpLogicalOr %bvec4_id %_nan %_inf
"""+complete()+"""%_clean = OpExtInst %f32vec4_id %234 FMax %empty %_fixed
%s570 = OpCompositeExtract %f32_id %_clean 0
%s571 = OpCompositeExtract %f32_id %_clean 1
%s572a = OpCompositeExtract %f32_id %_fixed 2
"""
    src=swap(src,section,replacement.replace('%_','%post_'))
    # Gamma 1/2.2 after the clamped color LUT. Avoid Log2(0), keep black exact.
    for x,y,z,e in [(603,608,615,612),(605,609,616,613),(607,610,617,614)]:
        src=swap(src,f'%{y} = OpExtInst %f32_id %234 Log2 %{x}',f'''%positive{x} = OpFOrdGreaterThan %bool_id %{x} %f32_id_0
%logInput{x} = OpSelect %f32_id %positive{x} %{x} %f32_id_1
%{y} = OpExtInst %f32_id %234 Log2 %logInput{x}''')
        src=swap(src,f'%{z} = OpExtInst %f32_id %234 Exp2 %{e}',f'''%pow{x} = OpExtInst %f32_id %234 Exp2 %{e}
%{z} = OpSelect %f32_id %positive{x} %pow{x} %f32_id_0''')
    return src
