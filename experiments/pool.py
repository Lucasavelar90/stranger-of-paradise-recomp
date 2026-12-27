from pathlib import Path
import subprocess, os,sys
base=Path(sys.argv[1]).resolve()
wd=Path(__file__).resolve().parent
dest=wd/'pool'
dest.mkdir(exist_ok=True)
bb=base/'bloodborne-android'
src=bb/'src'
sdk=Path(os.environ.get('ANDROID_SDK_ROOT',Path.home()/'AppData/Local/Android/Sdk'))
cc=sdk/'ndk/28.2.13676358/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android35-clang.cmd'
def mod(t,needle,value):
    assert t.count(needle)==1,needle
    return t.replace(needle,value)
def write(name,t):
    (dest/name).write_text(t,encoding='utf8')
def load(name):
    return (src/name).read_text(encoding='utf8')
t=load('runtime_thread.c')
t=mod(t,'int detached, finished, joined, host_owned;', 'int detached, finished, joined, host_owned, pooled;')
k='static void *host_start(void *p) {'
t=mod(t,k,(wd/'workers.inc').read_text()+'\n'+k)
t=mod(t,'    printf("Runtime: guest thread \'%s\' exited', '''    if (t->pooled) {
        collision_reset_modules();
        collision_reset_keys();
        current=NULL;
        pthread_mutex_lock(&lock);
        t->finished=1; ++exited; pthread_cond_broadcast(&collision_done);
        pthread_mutex_unlock(&lock);
        return NULL;
    }
    printf("Runtime: guest thread '%s' exited''')
t=mod(t,'    int e=pthread_create(&t->host,&host,host_start,t);','''    if (collision_start(t,&host)) { pthread_attr_destroy(&host); return 0; }
    int e=pthread_create(&t->host,&host,host_start,t);''')
t=mod(t,'    if (t->detached || t->joined) return ERR(22);','''    if (t->pooled) {
        pthread_mutex_lock(&lock);
        if (t->detached || t->joined) {pthread_mutex_unlock(&lock);return ERR(22);}
        t->joined=1;
        while (!t->finished) pthread_cond_wait(&collision_done,&lock);
        if (result) *result=t->result;
        ++joined_count;
        pthread_mutex_unlock(&lock);return 0;
    }
    if (t->detached || t->joined) return ERR(22);''')
t=mod(t,'    if (t->detached) return ERR(22);','''    if(t->pooled) {
        pthread_mutex_lock(&lock);
        int bad=t->detached||t->joined;
        if(!bad)t->detached=1;
        pthread_mutex_unlock(&lock);
        return bad?ERR(22):0;
    }
    if (t->detached) return ERR(22);''')
write('runtime_thread.c',t)
write('runtime.c',load('runtime.c')+'''
void collision_reset_modules(void) {
    for(int i=2;i<TLS_MODULES;i++){free(tls_blocks[i]);tls_blocks[i]=NULL;}
    guard_owner=0;
}
''')
write('runtime_kernel.c',load('runtime_kernel.c')+'''
void collision_reset_keys(void) {
    memset(key_values,0,sizeof key_values);
    memset(&signal_mask,0,sizeof signal_mask);
}
''')
sources=[src/'probe.c',src/'vulkan_smoke.c']+sorted(src.glob('runtime*.c'))
sources=[dest/x.name if x.name in ('runtime.c','runtime_kernel.c','runtime_thread.c') else x for x in sources]
subprocess.run([str(x) for x in [cc,'-O2','-fPIE','-pie','-DBB_PORT_ANDROID','-Wl,-z,max-page-size=16384','-Wl,-rpath,$ORIGIN/../lib','-I',bb,'-I',src,'-I',bb/'cpu','-I',base/'sop-100/inc-shim',*sources,base/'atrac-objects/libatrac9.a','-L',base/'android-runtime/bbport/bionic/lib','-lbbcpu','-lbbgpu','-lm','-ldl','-llog','-o',dest/'probe']],check=True)
