# Stranger of Paradise Recomp — Android

An experimental, community-oriented static recompilation of **Stranger of Paradise: Final Fantasy Origin** (PS4) for ARM64 Android.

> **Research prototype — not a release.** The game has reached interactive combat on a Galaxy S25 Ultra, but rendering is still incorrect and the project is not ready for normal play. This repository currently contains documentation only.

## Why this project?

The goal is to investigate native ARM64 execution of the PS4 version, rather than run the Windows build through a general-purpose compatibility layer. We are exploring ahead-of-time (AOT) recompilation of the game's x86-64 CPU code, with a PS4-compatible runtime and Vulkan graphics translation on Android.

## Current state

| Area | Status |
| --- | --- |
| Game target | PS4 CUSA29578, v1.00 tested; v1.32 not tested |
| AOT CPU translation | Full diagnostic build; 69,699 discovered functions |
| Android runtime | Loads the AOT image; game code and interactive combat observed |
| Rendering | 3D geometry, characters, HUD and effects visible; illumination/exposure defects remain |
| GPU | Adreno 830; Turnip drivers tested |
| Thread memory | Stack reuse passed a 180-second diagnostic run |
| Performance | Early interactive captures around 7–9 FPS; not a benchmark or performance target |
| Public build | None; no APK, game files, or generated game code in this repository |

## How it works

```mermaid
flowchart LR
  A["Your lawful PS4 game dump<br/>Local only"] --> B["x86-64 → ARM64<br/>Static recompilation"]
  B --> C["Android AOT runtime<br/>Kernel / imports / threads"]
  C --> D["GNM / GCN translation<br/>Vulkan renderer"]
  D --> E["Adreno GPU<br/>Interactive gameplay"]
```

The prototype adapts existing open-source work, rather than starting a new emulator from scratch. See [Technical status](STATUS.md) for the development history, [Roadmap](ROADMAP.md) for milestones, and [Contributing](CONTRIBUTING.md) for useful ways to help.

## Community priorities

- GPU texture layout, resource aliasing, image copies, shader translation and lighting.
- Reproducible Android runtime and build tooling.
- Compatibility research for v1.00 versus v1.32, using lawful copies.
- Measured performance and regression testing on different compatible devices.

Please do not request or submit game downloads, update packages, decrypted executables, or copyrighted game assets. Anyone with a legitimate copy can help by reporting their version, test environment, reproducible observations, and independently authored fixes.

## Credits and licensing

This project builds on the [Bloodborne Android Rebuild Tool](https://github.com/ducvd89/Bloodborne-android-rebuild-tool), [Bloodborne-Android](https://github.com/ducvd89/Bloodborne-Android), [shadPS4](https://github.com/shadps4-emu/shadPS4), and related work. See [upstream acknowledgments and licensing notes](UPSTREAM.md). All game names and trademarks belong to their respective owners. This is an unofficial fan research effort, not affiliated with Square Enix, Team Ninja, Sony, or the upstream projects.

**Status as of 21 December 2026.**
