"""Generate private Vulkan variants from six local, hash-named SPIR-V modules."""
from pathlib import Path
import os, re, struct, subprocess as sp, sys

if not __debug__:
 raise RuntimeError("Validation requires assertions enabled")
cache, tools, d = map(Path, sys.argv[1:])
d.mkdir(parents=True,exist_ok=True)
keys = {"36b63bc22cfcabcd","7c73d2e56c898b1e","b5df88c93cf2c86a",
        "c05096c73086a186","ca9f4622725a5a40","e31b5ca2aa5d2ef7"}
def call(tool,*args):
 return sp.check_output([tools/('spirv-'+tool+('.exe' if os.name=='nt' else '')),*args],text=True)
hdr=[]
for key in sorted(keys):
 f=cache/(key+'.spv')
 h=14695981039346656037
 for word, in struct.iter_unpack('<I', f.read_bytes()):
  h=((h^word)*1099511628211)&0xffffffffffffffff
 if '%016x'%h!=key:raise ValueError(f'Unexpected module {key}')
 s=call('dis',f)
 if 'BuiltIn SampleId' not in s:continue
 assert not re.search('SamplePosition|SampleMask|OpImageWrite|OpAtomic|InterpolateAtSample|OpDPdx|OpDPdy',s)
 assert s.count('OpLoad %u32_id %gl_SampleID')==1
 out=[]
 for l in s.splitlines():
  if 'OpCapability SampleRateShading' in l or re.search('OpDecorate .* Sample$',l):continue
  if 'OpEntryPoint' in l:l=l.replace(' %gl_SampleID ',' ')
  if 'OpLoad %u32_id %gl_SampleID' in l:l=l.replace('OpLoad %u32_id %gl_SampleID','OpCopyObject %u32_id %u32_id_0')
  if '%gl_SampleID' in l:
   assert 'OpDecorate' in l or 'OpName' in l or 'OpVariable' in l
   continue
  out.append(l)
 asm=d/(key+'.asm');asm.write_text('\n'.join(out)+'\n')
 q=d/(key+'.bin')
 call('as','--target-env','vulkan1.3',asm,'-o',q)
 call('opt','--target-env=vulkan1.3','--preserve-bindings','--ccp','--simplify-instructions','--eliminate-dead-code-aggressive','--redundancy-elimination',q,'-o',q)
 call('val','--target-env','vulkan1.3',q)
 v=call('dis',q)
 for op in ['OpImageSample','OpDemoteToHelperInvocation','OpStore','OpExecutionMode',' Binding ',' Location ']:
  assert s.count(op)==v.count(op),(f,op,s.count(op),v.count(op))
 raw=q.read_bytes()
 print(f.stem,len(f.read_bytes()),len(raw))
 hdr.append('case UINT64_C(0x'+f.stem+'): { static const uint32_t code[]={'+','.join(hex(x) for x, in struct.iter_unpack('<I',raw))+'};info.codeSize=sizeof(code);info.pCode=code;break;}')
assert len(hdr)==6
(d/'special42.h').write_text('\n'.join(hdr))
