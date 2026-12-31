"""Create a local FPS15 variant without modifying the baseline or AG's working files."""
from pathlib import Path
import ast,os,subprocess,sys
from hashlib import sha256

HERE=Path(__file__).resolve().parent
APK=Path(os.environ.get('SOP_APK_ROOT',HERE.parent))
ROOT=APK.parent
BB=ROOT/'bloodborne-android'
OUT=APK/'out-launcher037'
SDK=Path(os.environ.get('ANDROID_SDK_ROOT',Path.home()/'AppData/Local/Android/Sdk'))
BIN=SDK/'ndk/28.2.13676358/toolchains/llvm/prebuilt/windows-x86_64/bin'
AG=Path(os.environ.get('SOP_FPS15_SOURCE',HERE/'runtime'))
def swap(s,old,new):
    if s.count(old)!=1: raise ValueError('Unexpected source: '+old)
    return s.replace(old,new)
def output(name,s):
    p=OUT/name;p.write_text(s,encoding='utf-8',newline='\n');return p
def execute(*cmd):subprocess.run([str(x) for x in cmd],check=True)
