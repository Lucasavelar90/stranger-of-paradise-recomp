# Stranger of Paradise Recomp — Android

An unofficial research project adapting the PS4 version of **Stranger of Paradise: Final Fantasy Origin** to ARM64 Android. The prototype uses ahead-of-time x86-64 translation, a PS4 runtime and a Vulkan renderer.

[Measurements](bench/FPS6.md) · [Controller Lab](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/tag/v0.2.0-dev.1) · [Build](BUILD.md) · [Contribute](CONTRIBUTING.md)

## December 28, 2026 · FPS6 on Galaxy S25 Ultra

**Tiamat reached 14.64 FPS at 1280 × 720** in the final 160-interval sample, against 14.45 FPS in the paired FPS5 run. The median frame time stayed at 68.0 ms. The 95th percentile fell from 97.2 to 88.6 ms. The 30 FPS target remains open.

| [Tiamat · Whirlwind](media/fps6/tiamat-1820.png) | [Opening field · Cornelia](media/fps6/field-3500.png) |
| --- | --- |
| [![Whirlwind in the illuminated Tiamat arena](media/fps6/tiamat-1820.png)](media/fps6/tiamat-1820.png) | [![Jack in the golden field under the bright sky](media/fps6/field-3500.png)](media/fps6/field-3500.png) |
| FPS6 · 256 KiB setting · 14.64 FPS | FPS6 field test · 15.54 FPS in the last 160 intervals |

Select either image for the full 720p capture. [See the timing tables and two failed attempts](bench/FPS6.md) · [View the timing data](bench/fps6-720p.csv) · [Earlier Tiamat video, December 27](media/tiamat-720p.mp4).

## What can I run?

[Download SOP Controller Lab for ARM64 Android](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.2.0-dev.1/SOP-Controller-Lab-arm64.apk) to test the Android input layer with touch controls and gamepads. It runs without game files. **The public APK cannot launch the game or reproduce the video.** The internal build uses locally generated code, shaders and game data that are excluded from distribution.

You can build the lab, run the tests and analyze the frame timings from a clean checkout. Research on the full runtime needs additional local inputs. [BUILD.md](BUILD.md) describes both paths and the outstanding gaps.

## What changed

- **CPU and GPU synchronization.** FPS6 extends shader mirroring to graphics, compute and fetch programs. It keeps the graphics preparation path serial and avoids forcing a full drain on every CPU write fault.
- **Graphics.** Antigravity’s lighting and exposure corrections remained in place. The four tracked shader files matched their reference hashes. The two opening-field entry paths still need a matched visual test.
- **Stability.** Two scripted FPS6 field sessions ran with a 260-second timeout without a recorded Vulkan device loss. A parallel preparation experiment and an FPS5 run did lose the device. The cause remains under investigation.
- **Coverage.** The maintainer reported smoother play on the S25 Ultra. Testing covers CUSA29578 v1.00 on one phone. Longer sessions, campaign progression, other devices and v1.32 remain unverified.

[Technical history](STATUS.md) · [Roadmap](ROADMAP.md)

## Where to contribute

- [Android UI and native player](android/) — test mappings, dead zones, lifecycle and display scaling.
- [Compiler and runtime patches](patches/) — review title-specific changes against the pinned upstream revisions.
- [Graphics](graphics/) — inspect exposure, lighting, shader handling and render target sizes.
- [Benchmark harness](bench/) and [experiments](experiments/) — profile bottlenecks and reproduce regressions. Experimental worker reuse is disabled by default.
- [Build and validation tools](tools/) — improve portability and automate checks.

Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a report or pull request. Keep game files, generated title code, keys, saves and shader dumps local.

## Credits

Built on the work of [Bloodborne Android Rebuild Tool](https://github.com/ducvd89/Bloodborne-android-rebuild-tool), [Bloodborne-Android](https://github.com/ducvd89/Bloodborne-Android), [shadPS4](https://github.com/shadps4-emu/shadPS4) and other contributors. See [upstream credits and licensing](UPSTREAM.md). This project is independent of Square Enix, Team Ninja, Sony and the upstream projects. All game names and trademarks belong to their respective owners.
