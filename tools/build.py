"""Build a self-contained controller lab, or opt into a separate local integration."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "android"
RUNTIME = ("libbb_probe.so", "libbbgpu.so", "libbbcpu.so", "libc++_shared.so",
           "libcap_hook_apk.so", "libturnip_stablev2.so", "libbbaot-sopfix.so",
           "libbbaot-sopfix2.so", "libbbaot-sopfix3.so", "libbbaot-sopfix4.so")

def run(*args):
    subprocess.run(list(map(str, args)), check=True)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime-dir", type=Path, help="Private ARM64 libraries. Never publish this build.")
    args = parser.parse_args()
    local = args.runtime_dir
    sdk = Path(os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or
               Path.home()/"AppData/Local/Android/Sdk")
    java = Path(os.environ.get("JAVA_HOME") or "C:/Program Files/Android/Android Studio/jbr")
    os.environ["JAVA_HOME"] = str(java)
    bt = sdk/"build-tools/35.0.0"
    jar = sdk/"platforms/android-35/android.jar"
    cc = sdk/"ndk/28.2.13676358/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd"
    out = ROOT/"build"/("local" if local else "public")
    out.mkdir(parents=True, exist_ok=True)
    key = Path(os.environ.get("SOP_KEYSTORE") or ROOT/"build/developer.p12").resolve()
    if not key.exists():
        if "SOP_KEYSTORE" in os.environ:
            parser.error("SOP_KEYSTORE does not exist")
        import secrets
        # A local test key and its password live only in the ignored build folder.
        password = secrets.token_urlsafe(32)
        with key.with_suffix(".password").open("x") as stream:
            stream.write(password)
        os.environ["SOP_STORE_PASS"] = password
        run(java/"bin/keytool.exe", "-genkeypair", "-alias", "soplab", "-keyalg", "RSA",
            "-keysize", "3072", "-validity", "3650", "-dname", "CN=SOP Controller Lab",
            "-keystore", key, "-storetype", "PKCS12", "-storepass:env", "SOP_STORE_PASS")
    elif "SOP_KEYSTORE" not in os.environ:
        os.environ["SOP_STORE_PASS"] = key.with_suffix(".password").read_text().strip()
    if not os.environ.get("SOP_STORE_PASS"):
        parser.error("Set SOP_STORE_PASS for the signing key")
    with tempfile.TemporaryDirectory(dir=out) as folder:
        tmp = Path(folder)
        cls, dex = tmp/"classes", tmp/"dex"
        cls.mkdir()
        dex.mkdir()
        manifest = (APP/"AndroidManifest.xml").read_text(encoding="utf-8")
        if local:
            manifest = manifest.replace('package="com.sop.recomp.lab"', 'package="com.sop.recomp.local"')
            manifest = manifest.replace('android:label="SOP Controller Lab"', 'android:debuggable="true" android:label="SOP Local"')
        (tmp/"AndroidManifest.xml").write_text(manifest, encoding="utf-8")
        player = tmp/"libplayer.so"
        run(cc, "-shared", "-fPIC", "-O2", "-Wall", "-Wextra", "-Wl,-z,max-page-size=16384",
            "-Wl,-soname,libplayer.so", APP/"jni/player.c", "-lEGL", "-lGLESv2", "-landroid",
            "-laaudio", "-llog", "-o", player)
        run(java/"bin/javac.exe", "-encoding", "UTF-8", "--release", "8", "-classpath", jar,
            "-d", cls, APP/"MainActivity.java")
        run(bt/"d8.bat", "--release", "--min-api", "28", "--lib", jar, "--output", dex,
            *sorted(cls.rglob("*.class")))
        apk = tmp/"unsigned.apk"
        run(bt/"aapt.exe", "package", "-f", "-M", tmp/"AndroidManifest.xml",
            "-S", APP/"res", "-I", jar, "-F", apk)
        with zipfile.ZipFile(apk,"a",compression=zipfile.ZIP_DEFLATED) as z:
            z.write(dex/"classes.dex","classes.dex")
            z.write(player, "lib/arm64-v8a/libplayer.so")
            if local:
                for lib in RUNTIME:
                    z.write(local/lib, "lib/arm64-v8a/"+lib)
        run(bt/"zipalign.exe", "-f", "4", apk, tmp/"aligned.apk")
        target = out/("PRIVATE-local.apk" if local else "SOP-Controller-Lab-arm64.apk")
        run(bt/"apksigner.bat", "sign", "--ks", key, "--ks-pass", "env:SOP_STORE_PASS",
            "--out", tmp/"signed.apk", tmp/"aligned.apk")
        run(bt/"apksigner.bat", "verify", "--verbose", tmp/"signed.apk")
        if not local:
            from check_apk import check
            check(tmp/"signed.apk")
        shutil.copyfile(tmp/"signed.apk", target)
        print(target)

if __name__ == "__main__":
    main()
