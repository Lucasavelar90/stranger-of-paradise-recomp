# Building and testing

## Controller Lab from a clean checkout

The public target builds on Windows x64 using Python 3.11 or newer, Git, a JDK with javac and keytool (Android Studio's bundled JBR works), Android SDK Platform 35, Build Tools 35.0.0, Platform Tools and NDK 28.2.13676358. The scripts use the Windows NDK host tools. Set `ANDROID_SDK_ROOT` (or `ANDROID_HOME`) and `JAVA_HOME` if installed outside the per-user Android SDK and standard Android Studio JBR locations.

Run from the repository root in PowerShell. No Python packages or game files are required.

~~~powershell
python -m unittest discover -s tests -v
python tools/build.py
$apk = "build/public/SOP-Controller-Lab-arm64.apk"
python tools/check_apk.py $apk
Get-FileHash $apk -Algorithm SHA256
adb install -r $apk
adb shell am start -W -n com.sop.recomp.lab/com.sop.recomp.MainActivity
~~~

For installation, put Android Platform Tools on PATH and use a connected test device with USB debugging authorized. The lab targets ARM64, Android 9 (API 28) or later and OpenGL ES 3.0. It requests no Android permissions. The previous public lab ran on a Galaxy S25 Ultra. The 0.3.8 Controller Lab package passed offline signing and contents checks. Physical gamepad hotplug and mappings still need hands-on validation.

Move both sticks, press and release buttons together, switch between touch and gamepad, then background and resume the app. Report stuck inputs, incorrect labels, dead zones or clipped controls. The output selector stores a preference for the next launch. Lab mode has no game scene to resize.

The script compiles Java and native C, packages resources, aligns, signs and verifies the APK. The first build creates a development key and password under ignored `build/`. Keep both private. For a custom PKCS12 key with alias `soplab` set `SOP_KEYSTORE` and `SOP_STORE_PASS` in the process environment. Local builds use different signing keys from the release, so Android may reject an in-place update. Use a separate test profile or device. Compare release downloads with the attached SHA256SUMS.txt, not with your own build.

## 0.3.8 launcher and graphics components

See the [component guide](experiments/launcher038/) for save and frame policy tests, JNI compilation, optional Vulkan variants and the additional runtime patch.

## Runtime research with local inputs

This is a partial integration path for contributors who already have prepared local inputs. **There is no end-to-end game builder in this checkout.** No game dump, prepared image, AOT output, cache, driver, firmware or save is provided. Keep your own lawful materials and all generated artifacts outside this repository.

### Apply the changes

From the repository root, use clean sibling checkouts. The compiler and runtime are independently modified versions. See [notices](UPSTREAM.md).

~~~powershell
git clone https://github.com/ducvd89/Bloodborne-Android.git ../runtime
git -C ../runtime checkout --detach d9750900a6472eedc511748e1e640a8798533075
git -C ../runtime apply --check "$PWD/patches/runtime.patch"
git -C ../runtime apply "$PWD/patches/runtime.patch"

git clone https://github.com/ducvd89/Bloodborne-android-rebuild-tool.git ../compiler
git -C ../compiler checkout --detach 6ebb33b0c729a3942fddaa03965360c699d7d900
git -C ../compiler apply --check "$PWD/patches/compiler.patch"
git -C ../compiler apply "$PWD/patches/compiler.patch"
~~~

Use the upstream build instructions and dependency revisions for FEX and LLVM. The experimental compiler profile requires `BB_SOP_EXPERIMENTAL=1`. The runtime uses `--sop`. Only CUSA29578 v1.00 was tested. Version recognition does not imply compatibility. Both patch sets were checked against the recorded bases. The full compiler was not rebuilt as part of this release check.

### Rebuild individual components

The example assumes your separate private working directory is `../study`. Use the public shadPS4 source at `620a7e1348746cca129265ced1e489e5c127bc5a` in `../shadPS4` and LibAtrac9 at `efca2e3af35562a09a9bb6deed90e45b4b824dc4` under `../runtime/third_party/LibAtrac9`. The probe needs the LibAtrac9 C headers, an ARM64 Android static archive and ABI-compatible libbbcpu.so and libbbgpu.so in the indicated directories.

~~~powershell
python tools/imports.py ../study/boot-linked.bin ../shadPS4/src/core/aerolib/aerolib.inl ../runtime
python tools/native.py probe --runtime ../runtime --atrac ../study/libatrac9.a --lib ../study/lib
python tools/native.py graphics --study ../study
python tools/native.py bench
~~~

Each native target can run independently. The import script creates `src/sop_import_names.inc` once in the runtime checkout. Keep that file out of commits there. The 1.00 reference produced 801 entries. The graphics script needs the previously captured original and corrected shader inputs in `sop-100/lighting-spv` and `sop-100/cache-scan/apk-97.spv` under the study directory. See [the generator](graphics/prepare.py) for the exact filenames and SPIR-V validation. Those private caches cannot be reconstructed by the public script alone.

The outputs under `build/native/` are the probe, graphics hook, arena runner and optional instrumentation library. For a private integration, assemble the ten libraries listed in [RUNTIME](tools/build.py) under `../study/lib`. These include the four title-specific AOT supplements. The public lab has none of these libraries.

~~~powershell
python tools/build.py --runtime-dir ../study/lib
~~~

This creates a separate debuggable `build/local/PRIVATE-local.apk` with package `com.sop.recomp.local`. Keep it private. The application expects `libbbaot.so`, `boot-linked.bin`, `content.bin` and `setpc-inline.bin` in its internal files directory and `app0/` under its app-specific external files directory. The separate app ID has its own data. This packaging step does not produce those files or transfer a save.

## Arena benchmark

For the device harness, use an isolated, executable Android scratch directory with the following contents. Copy the test profile and warm caches into `seed/`. Never point that directory at active saves. Use a fresh run name for each test. The runner intentionally stops its child after sampling.

~~~text
arena
run.sh
seed/
lib/                       same private runtime libraries as above
input/app0/
input/lib/libbbaot-o2.so
input/boot-linked.bin
input/content.bin
input/setpc-inline.bin
~~~

Copy `arena` from the native build and `run.sh` from [bench](bench/). On the device, run one test at a time. The last positional argument is a timeout in seconds. Keep 1280 × 720 for the HUD detector.

~~~sh
sh run.sh reference 1280 720 240
sh run.sh serial 1280 720 240 BB_BREADCRUMBS=0 BB_ASYNC_FENCES=0 BB_DRAW_PIPE=0 BB_PREP_WORKERS=1 BB_VK_RECORD_THREAD=0 BB_FAULT_DRAIN=always
sh run.sh queue 1280 720 240 BB_BREADCRUMBS=0 BB_ASYNC_SUBMIT=1 BB_HOIST_COPIES=1 BB_FAULT_SKIP_TEXTURES=1 BB_PREP_WORKERS=3
~~~

The runner sends Cross during startup. An arena-ready profile is required. Review the three snapshots per run for valid combat. Retrieve each run's `bench.log` under a unique name, such as `reference.log`. From the host with an existing output folder, run `python bench/medir.py build ../study/reference.log ../study/serial.log`. This writes `build/Tiamat-720p.csv` using semicolon delimiters and decimal commas. Keep raw logs and captures private. The [published dataset](bench/tiamat-720p.csv) can be analyzed independently of the device.

The collision worker experiment in [experiments](experiments/) used a separate study layout. It was slower in this sample and is excluded from the default build.
