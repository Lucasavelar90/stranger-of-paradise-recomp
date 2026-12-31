# Launcher and runtime research · 0.3.8

This directory tracks the local Android player separately from the [public input lab](../../android/). The launcher package is different. Keep signing material and game inputs outside the repository. A fresh checkout can compile the Java sources, run synthetic tests and build the JNI player. Running a title also requires private inputs.

## Component checks

Use the JDK, Android SDK and NDK in [BUILD.md](../../BUILD.md). Run these commands from the repository root in PowerShell.

~~~powershell
$x = "experiments/launcher038"
$sdk = $env:ANDROID_SDK_ROOT
$ndk = "$sdk/ndk/28.2.13676358"
$cc = "$ndk/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
New-Item -ItemType Directory -Force build/check38 | Out-Null
javac -encoding UTF-8 -d build/check38 "$x/src/FrameMode.java" "$x/src/SaveStore.java" "$x/tests/TestMode.java" "$x/tests/SaveTest.java"
java -cp build/check38 com.sop.recomp.TestMode
java -cp build/check38 com.sop.recomp.SaveTest build
javac -encoding UTF-8 --release 8 -classpath "$sdk/platforms/android-35/android.jar" -d build/launcher38 (Get-ChildItem "$x/src/*.java").FullName
& $cc --target=aarch64-linux-android28 -O2 -fPIC -shared "-Wl,-z,max-page-size=16384" "-Wl,-soname,libplayer.so" "$x/player.c" -lEGL -lGLESv2 -landroid -laaudio -llog -o build/libplayer.so
~~~

SaveTest creates synthetic files in a temporary directory. FrameMode covers thermal recovery and video status. The JNI fixture in tests is for emulators only.

## Local integration

- Apply the main runtime patch described in BUILD.md to Bloodborne-Android d975090, then apply [launcher.patch](runtime/launcher.patch) in that checkout. The second patch assumes the first one is already present. It covers memory, timing, file access and audio. Include this directory and runtime/ in the native include paths. Link game_clock.c with the probe. The probe also depends on local ABI shims, CPU/GPU libraries and the audio decoder.
- [FPS15](runtime/fps15_programs.inc) contains the program mirror, direct readback gates and command deduplication. The capture hook expects private point-coordinate and shader correction headers. Five embedded SPIR-V arrays are replaced by local header includes. The helper scripts are source references for the local build tree. Set SOP_APK_ROOT and SOP_FPS15_SOURCE for that tree.
- The Android manifest references local icon and string resources. Packaging also depends on translated assets, local caches, AOT outputs, additional native libraries and a prepared game installation. These are omitted. The controller APK does not contain them.
- The 720p wrapper is optional. To reproduce its shader header locally, supply the six original SPIR-V modules named by lowercase 16-digit hashes with a .spv extension. The generator checks the word-wise FNV fingerprint, validates the transformed modules and writes everything under build. Never commit the generated header.

~~~powershell
python "$x/specialize.py" $env:SOP_SPV_CACHE "$ndk/shader-tools/windows-x86_64" build/variants
& $cc --target=aarch64-linux-android29 -O2 -shared -fPIC -I build/variants "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined" "-Wl,-soname,libcastle43.so" "$x/clean43.c" -ldl -o build/libcastle43.so
~~~

See the [benchmark protocol](../../bench/lab038/) and [upstream notices](../../UPSTREAM.md). Do not install a differently signed test build over a working profile. Use separate test data and verify backups before testing recovery.
