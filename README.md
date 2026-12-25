# Stranger of Paradise Recomp — Android

An experimental, community-oriented static recompilation of **Stranger of Paradise: Final Fantasy Origin** (PS4) for ARM64 Android.

> **Research prototype — not a release.** The game has reached interactive combat on a Galaxy S25 Ultra, and the Tiamat arena exposure defect has been corrected in internal testing. A separate HDR lighting discrepancy remains in the field, and the project is not ready for normal play. This repository currently contains documentation and development screenshots only.

## Why this project?

The goal is to investigate native ARM64 execution of the PS4 version, rather than run the Windows build through a general-purpose compatibility layer. We are exploring ahead-of-time (AOT) recompilation of the game's x86-64 CPU code, with a PS4-compatible runtime and Vulkan graphics translation on Android.

## Current state

| Area | Status |
| --- | --- |
| Game target | PS4 CUSA29578, v1.00 tested; v1.32 not tested |
| AOT CPU translation | Full diagnostic build; 69,699 discovered functions |
| Android runtime | Loads the AOT image; game code and interactive combat observed |
| Rendering | Tiamat exposure corrected in the 25 December internal build; separate field HDR lighting discrepancy remains |
| GPU | Adreno 830; Turnip drivers tested |
| Thread memory | Stack reuse passed a 180-second diagnostic run |
| Performance | 25 December screenshots show 8.5 FPS in Tiamat and 21.6 FPS in the field; scene-specific readings, not standardized benchmarks |
| Public build | None; no APK, game files, or generated game code in this repository |

## Development update — 25 December 2026

The internal Android build now renders the Tiamat arena with dynamic exposure after a correction to the luminance histogram range. The team measured the actual tone-mapping multiplier on the S25 Ultra and corrected the compute shaders rather than forcing a constant exposure. The arena remained visible through tornado effects and the final attack in the reported test.

The field still exhibits a separate HDR-lighting discrepancy despite matching exposure values on two entry paths. Graphics correctness across the game, performance, and broader device/campaign validation remain open.

See [the technical update](STATUS.md#25-december--runtime-exposure-diagnosis-and-tiamat-fix) for measurements and remaining work.

### On-device screenshots (25 December)

![Tiamat combat after the exposure correction, with touch controls and an 8.5 FPS reading](2026-12-25-tiamat.png)

*Tiamat arena: visible characters, HUD, geometry and lighting. On-screen reading: 8.5 FPS.*

![Outdoor field with touch controls and a 21.6 FPS reading; HDR discrepancy remains](2026-12-25-field.png)

*Field: visible outdoor scene with unresolved HDR lighting. On-screen reading: 21.6 FPS.*

Both are experimental development captures, not standardized benchmarks or evidence of full campaign compatibility.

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

**Status as of 25 December 2026.**
