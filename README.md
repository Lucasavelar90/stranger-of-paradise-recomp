# Stranger of Paradise Recomp — Android

An unofficial research project adapting the PS4 version of **Stranger of Paradise: Final Fantasy Origin** to ARM64 Android. The prototype uses ahead-of-time x86-64 translation, a PS4 runtime and a Vulkan renderer.

## 0.3.8 Lab · Cornelia Castle on Galaxy S25 Ultra

[Release and files](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/tag/v0.3.8-lab) · [Controller Lab APK](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/SOP-Controller-Lab-arm64.apk) · [Results and data](bench/lab038/) · [Launcher and runtime source](experiments/launcher038/) · [Build](BUILD.md)

| [Watch the castle walkthrough · 18 s](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/castle-720p.mp4) | [Watch touch controls in the field · 18 s](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/field-720p.mp4) |
| --- | --- |
| [![The party entering the throne room](media/lab038/castle.png)](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/castle-720p.mp4) | [![Opening field with the in-app frame counter](media/lab038/field.png)](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/field-720p.mp4) |
| Isolated 1280 × 720 capture with the 0.3.8 runtime | Android screen recording with a 720p game surface |

Both clips are silent and run at recorded speed. [Launcher settings](media/lab038/launcher.png) · [Portuguese menu](media/lab038/continue.png) · [Staircase detail](media/lab038/stairs.png)

**Performance mode improved frame rate by 8.3–10.7%** in two alternating tests with a fixed camera in the throne room. The best paired run went from 17.41 to 19.28 FPS. The main tradeoff is visible edge detail. The original rendering profile remains the default. **Sustained 30 FPS remains an open goal.** The clips show gameplay and use a different workload from the benchmark.

### What can I run?

The public **Controller Lab** tests touch input and physical controllers. It now hides the touch controls when a gamepad connects and brings them back on disconnect. The HUD toggle remains available. Controller Lab cannot run the game. The videos use a separate local build with private AOT code, game data, shader variants and runtime libraries. Read the [component guide](experiments/launcher038/) before attempting local integration.

### Changes since FPS6

- **Rendering and timing.** Shader mirroring, guarded direct GPU readback, Vulkan state deduplication, castle shadow repairs and optional variable rate shading. The 20, adaptive 25 and 30 FPS limits apply to gameplay. Video playback uses its own clock.
- **Launcher.** Automatic and manual save backups, import, export, recovery, resolution changes with restart, gamepad detection and an in-game settings menu.
- **Audio and Portuguese.** Stereo mixing, routing and short-effect changes, plus Brazilian Portuguese text and interface work. Effects, footsteps, embedded artwork and translation coverage still need review. The castle clip shows a Spanish area title.

## Earlier results

## December 28, 2026 · FPS6 on Galaxy S25 Ultra

**Tiamat reached 14.64 FPS at 1280 × 720** in the final 160-interval sample, against 14.45 FPS in the paired FPS5 run. The median frame time stayed at 68.0 ms. The 95th percentile fell from 97.2 to 88.6 ms. The 30 FPS target remains open.

| [Tiamat · Whirlwind](media/fps6/tiamat-1820.png) | [Opening field · Cornelia](media/fps6/field-3500.png) |
| --- | --- |
| [![Whirlwind in the illuminated Tiamat arena](media/fps6/tiamat-1820.png)](media/fps6/tiamat-1820.png) | [![Jack in the golden field under the bright sky](media/fps6/field-3500.png)](media/fps6/field-3500.png) |
| FPS6 · 256 KiB setting · 14.64 FPS | FPS6 field test · 15.54 FPS in the last 160 intervals |

Select either image for the full 720p capture. [See the timing tables and two failed attempts](bench/FPS6.md) · [View the timing data](bench/fps6-720p.csv) · [Earlier Tiamat video, December 27](media/tiamat-720p.mp4).

### FPS6 notes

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
