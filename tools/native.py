"""Build private test binaries from local inputs. Never add build/ to a release."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
cli = argparse.ArgumentParser(description=__doc__)
cli.add_argument("target", choices=["bench", "graphics", "probe"])
cli.add_argument("--study", type=Path, help="Study containing sop-100/lighting-spv and sop-100/cache-scan")
cli.add_argument("--runtime", type=Path, help="Patched Bloodborne-Android tree with the local import header")
cli.add_argument("--lib", type=Path, help="Directory containing compatible libbbcpu.so and libbbgpu.so")
cli.add_argument("--atrac", type=Path, help="ARM64 static libatrac9.a")
args = cli.parse_args()
sdk = Path(os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or
           Path.home()/"AppData/Local/Android/Sdk")
ndk = sdk/"ndk/28.2.13676358"
toolchain = ndk/"toolchains/llvm/prebuilt/windows-x86_64/bin"
cc = toolchain/"aarch64-linux-android28-clang.cmd"
out = root/"build"/"native"
out.mkdir(parents=True, exist_ok=True)
def run(*a):
    subprocess.run([str(x) for x in a],check=True)
flags = ["-O2", "-Wl,-z,max-page-size=16384"]
if args.target == "bench":
    run(cc, *flags, root/"bench/arena.c", "-landroid", "-o", out/"arena")
    run(cc, *flags, "-shared", "-fPIC", root/"bench/track.c", "-ldl", "-o", out/"libtrack.so")
elif args.target == "graphics":
    if not args.study:
        cli.error("Supply --study")
    run(sys.executable, root/"graphics/prepare.py", args.study, ndk)
    run(cc, *flags, "-shared", "-fPIC", "-Wl,-soname,libcap_hook_apk.so",
        "-I", root/"build/shaders", root/"graphics/hook.c", root/"graphics/cap_hook_translate.S",
        "-ldl", "-o", out/"libcap_hook_apk.so")
else:
    if not (args.runtime and args.atrac and args.lib):
        cli.error("Supply --runtime, --lib and --atrac")
    bb = args.runtime.resolve()
    src = bb/"src"
    sources = [src/"probe.c", src/"vulkan_smoke.c", *sorted(src.glob("runtime*.c"))]
    run(toolchain/"aarch64-linux-android35-clang.cmd", *flags, "-fPIE", "-pie", "-DBB_PORT_ANDROID",
        "-Wl,-rpath,$ORIGIN/../lib", "-I", bb, "-I", src, "-I", bb/"cpu", *sources,
        args.atrac, "-L", args.lib, "-lbbcpu", "-lbbgpu", "-lm", "-ldl", "-llog",
        "-o", out/"libbb_probe.so")
