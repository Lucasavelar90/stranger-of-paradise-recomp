"""Switch only the tested permutations of the two cascaded shadow receivers."""
from pathlib import Path
import hashlib,os
from native import HERE,swap
def install_shadow(text,fp):
    src=Path(os.environ.get('SOP_SHADOW_SOURCE',HERE/'local-shaders'))
    arrays=on=undo=''
    for key,expected in [('12a2a9eb','1105a48d3a0fd781bd7768c54cda5f276c5fb7f565b966c4ec27dc4f38075cbf'),
                         ('2bea2847','a26770b5b4a4e0d4d4316402de403c70561eff55e8c6aea112b983b8efcb3691')]:
        dat=(src/(key+'.spv')).read_bytes()
        fix=(src/(key+'.blend.spv')).read_bytes()
        assert hashlib.sha256(dat).hexdigest()==expected
        for tag,b in [('old',dat),('new',fix)]:
            assert len(b)%4==0 and b[:4]==b'\x03\x02\x23\x07'
            arrays+=f'static const uint32_t {tag}{key}[]={{'+','.join(
                hex(int.from_bytes(b[i:i+4],'little')) for i in range(0,len(b),4))+'};\n'
        on+=f'{{"{key}",{len(dat)//4},UINT64_C({fp(dat)}),new{key},sizeof(new{key})}},\n'
        undo+=f'{{"{key}",{len(fix)//4},UINT64_C({fp(fix)}),old{key},sizeof(old{key})}},\n'
    prefix='#include "shader_fixes_faithful.h"'
    text=swap(text,prefix,prefix+'\n'+arrays+'static const ShaderFix blend_on[]={'+on+'};\nstatic const ShaderFix blend_off[]={'+undo+'};\n')
    before='    return real(words,count,device,location);'
    text=swap(text,before,r'''    const char *blend=getenv("SOP_SHADOW_BLEND");
    if(blend && *blend=='1') for(int i=0;i<2;i++){
        const ShaderFix *f=&blend_on[i];
        if(matches(f,words,count)){
            words=f->fixed;count=f->size/4;
            fprintf(stderr,"SOP shadow blend %s\n",f->key);
            break;
        }
    }
'''+before)
    start="    repair_cache(home,mode&&mode[0]=='1'?&on:&undo);"
    return swap(text,start,start+r'''
    const char *blend=getenv("SOP_SHADOW_BLEND");
    for(int i=0;i<2;i++)
        repair_cache(home,(blend&&*blend=='1')?&blend_on[i]:&blend_off[i]);''')
