# Stranger of Paradise Recomp — Android

An unofficial research project adapting the PS4 version of **Stranger of Paradise: Final Fantasy Origin** to ARM64 Android. The prototype uses ahead-of-time x86-64 translation, a PS4 runtime and a Vulkan renderer.

[Watch the Tiamat fight · 15 seconds · 720p MP4](https://raw.githubusercontent.com/Lucasavelar90/stranger-of-paradise-recomp/main/media/tiamat-720p.mp4) · [Development release](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/tag/v0.2.0-dev.1) · [Build instructions](BUILD.md) · [Contribute](CONTRIBUTING.md)

[![Tiamat combat on the Galaxy S25 Ultra. Select the image to open the video.](media/tiamat-720p.png)](https://raw.githubusercontent.com/Lucasavelar90/stranger-of-paradise-recomp/main/media/tiamat-720p.mp4)

*Galaxy S25 Ultra, internal CUSA29578 v1.00 build, 27 December 2026. Real-time capture with scripted input, no audio or touch overlay. [Browse the original MP4](media/tiamat-720p.mp4).*

## What can I run?

[Download SOP Controller Lab for ARM64 Android](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.2.0-dev.1/SOP-Controller-Lab-arm64.apk) to test the Android input layer with touch controls and gamepads. It runs without game files. **The public APK cannot launch the game or reproduce the video.** The internal build uses locally generated code, shaders and game data that are excluded from distribution.

You can build the lab, run the tests and analyze the frame timings from a clean checkout. Research on the full runtime needs additional local inputs. [BUILD.md](BUILD.md) describes both paths and the outstanding gaps.

## Progress on 27 December 2026

| Area | Evidence |
| --- | --- |
| Gameplay | Interactive combat observed on the S25 Ultra with Adreno 830. Only PS4 CUSA29578 v1.00 tested. |
| Rendering | Tiamat and the [opening field](media/field-720p.png) are visible after Antigravity's lighting and exposure fixes. Both field entry paths still need a matched retest. |
| Tiamat at 1280 × 720 | Reference **6.98 FPS**, reduced threading **7.19 FPS** across two runs each. The second pair was nearly tied. The 30 FPS target remains open. |
| Resolution | A 640 × 360 output still showed 1280 × 720 scene draws. The selector alone cannot establish internal resolution. |
| Coverage | Campaign progression, other devices, sustained sessions and v1.32 remain unverified. |

See the [measurements and history](STATUS.md), [960 frame intervals](bench/tiamat-720p.csv) and [roadmap](ROADMAP.md).

## Where to contribute

- [Android UI and native player](android/) — test mappings, dead zones, lifecycle and display scaling.
- [Compiler and runtime patches](patches/) — review title-specific changes against the pinned upstream revisions.
- [Graphics](graphics/) — inspect exposure, lighting, shader handling and render target sizes.
- [Benchmark harness](bench/) and [experiments](experiments/) — profile bottlenecks and reproduce regressions. Experimental worker reuse is disabled by default.
- [Build and validation tools](tools/) — improve portability and automate checks.

Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a report or pull request. Keep game files, generated title code, keys, saves and shader dumps local.

## Credits

Built on the work of [Bloodborne Android Rebuild Tool](https://github.com/ducvd89/Bloodborne-android-rebuild-tool), [Bloodborne-Android](https://github.com/ducvd89/Bloodborne-Android), [shadPS4](https://github.com/shadps4-emu/shadPS4) and other contributors. See [upstream credits and licensing](UPSTREAM.md). This project is independent of Square Enix, Team Ninja, Sony and the upstream projects. All game names and trademarks belong to their respective owners.
