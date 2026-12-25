# Technical status

Last updated: 25 December 2026. This summary is based on internal development experiments and the maintainer's hands-on gameplay tests, including the 25 December developer report. Figures below are development observations, not independent benchmarks.

## 1. Architecture and original feasibility study (19 December)

The selected path targets the PS4 release on Android ARM64. The Bloodborne rebuild compiler offers FEX lifting, LLVM lowering, entry-point discovery, dispatch tables and AArch64 ELF output. The corresponding Android runtime provides the guest CPU state, memory, threads, kernel and graphics interfaces. shadPS4 contributes GNM/GCN graphics translation into Vulkan.

The upstream runtime and compiler were originally configured for Bloodborne v1.09. Title validation, module initializers, NID/import mappings and game-specific hooks required adaptation for Stranger of Paradise. AOT-only execution reports missing entries rather than silently executing unsupported code.

## 2. Version and compilation

- Target examined: PS4 CUSA29578, APP_VER=01.00. Version 1.32 remains a separate unvalidated target.
- Initial executable inventory: 65,023 FDE functions, 772 imports and 226,102 relocations. Integrated preparation included the game's executable, libc and libSceFios2.
- A 500-function sample compiled with zero lifting failures. The full diagnostic build subsequently reached **69,699 functions, 124,085 translation units and 76,870,409 IR operations**, with zero reported lifting failures.
- The diagnostic build took 221.8 seconds on the development host, using no optimization. It still had 207 units containing unsupported-operation traps and 3,984 unresolved indirect jump-table branches. Zero lifting failures does **not** imply complete execution coverage.
- A compiler stack-overflow obstacle on Windows was resolved in an isolated test build by increasing its stack reservation. Generated code and build outputs are deliberately not distributed.

## 3. Android execution

Runtime experiments ran on a Galaxy S25 Ultra (Snapdragon 8 Elite, Adreno 830). The AOT image integrity check passed. Native module initializers returned successfully, followed by execution of the game's own recompiled code. The CPU-only test reached graphics initialization.

Subsequent iterations addressed missing entry points and unsupported vector operations, guest thread initialization, memory and synchronization primitives, and import aliases. Some HLE implementations remain approximate and need wider validation.

The first GPU tests initialized Vulkan, with hundreds of registered renderer symbols. The system driver rejected a structurally valid compute shader; alternative Turnip drivers allowed execution to advance. Experimental shader handling expanded GCN indirect branch tables into valid control flow. The project reached Stage 1 with the assistance of both Codex and Antigravity.

## 4. Graphics and stability

Early tests on Turnip advanced thousands of graphics operations but produced black frames. Thread stacks were not being reused, eventually exhausting the guest memory allocator. Stack reuse was implemented and a subsequent **180-second run presented 2,223 frames without the earlier stack-allocation failure**. The presentation count is not gameplay FPS.

The first recognizable combat scene rendered against Tiamat: HUD, characters, arena and effects were visible. Illumination remained too dark or black. Experiments with neutral exposure recovered visible geometry but caused severe overexposure.

The maintainer later verified interactive gameplay on the S25 Ultra; captured rates were around 7.4–8.9 FPS. These were diagnostic builds without normal optimizations, with synchronous Vulkan submission and GMEM disabled. Full campaign completion, stable frame pacing and visual correctness have not been established.

### Earlier investigation (21 December)

Tracing is focusing on how IBL (image-based lighting) and SH (spherical harmonics) textures are created, detiled, copied and represented by the texture cache. One trace identified a 210-layer image and another image whose layer count grew to six. The hypothesis is a resource-layout or image-copy discrepancy affecting lighting. The team is comparing shader variants for invalid floating-point values (NaN/Inf). At that point, the root cause and a durable fix had not been confirmed.

A related shadPS4 [compatibility report #2098](https://github.com/shadps4-compatibility/shadps4-game-compatibility/issues/2098) for v1.32 describes image overlap/copy warnings. It is an independent reference, not proof that the v1.00 Android defect has the same cause.

### 25 December — runtime exposure diagnosis and Tiamat fix

The latest internal report describes tests on the same Galaxy S25 Ultra, using the `out-native-ae` baseline. A temporary in-memory instrumentation of the tone-mapping fragment shader (`55bec1a6`) encoded six 32-bit values into a small on-screen binary grid. The grid was decoded from lossless captures of Tiamat and the field, with the calibration word `0xA5A55A5A` matching in both scenes. No separate diagnostic buffer, new Vulkan binding, or persistent shader-cache change was needed.

| Runtime value | Tiamat (pre-fix) | Field, direct transition (pre-fix) |
| --- | ---: | ---: |
| Calibration word | `0xA5A55A5A` | `0xA5A55A5A` |
| Exposure selector | -1 | -1 |
| Exposure texture E | 0.000053134263 | 0.00240458222 |
| Reciprocal 1/E | 18820.248 | 415.87265 |
| Effective tone-mapping multiplier | 0.000053134263 | 0.00240458222 |
| Gamma exponent | 1 | 1 |

These measurements confirmed that tone mapping was using the exposure produced by the exposure texture, not a constant fallback. The developer report identified a mismatch: the histogram operated over luminances of 4096–65536, while the game supplied bounds of 32–1024. The resulting minimum-clamped exposure made Tiamat excessively dark.

The two exposure compute shaders were adjusted to reconstruct the histogram range when this mismatch occurs while retaining temporal adaptation. Reported results on the installed internal test build:

| Scene | Before | After |
| --- | ---: | ---: |
| Tiamat | 0.0000531 | ~0.0025 (dynamic) |
| Field | 0.0024046 | 0.0024046 |

The Tiamat arena remained visible during tornado effects and the final attack in the reported test. Temporary instrumentation was removed before the final internal build. The existing `97abdddb` modification and driver were retained, and cached shader files on disk were not changed.

**Remaining graphics blocker:** the field still receives different HDR lighting before tone mapping depending on how it is entered, even though the exposure is identical across the two entry paths. The origin of that difference is unresolved. The Tiamat result is a scoped exposure milestone, not proof that all shader artifacts or campaign scenes are fixed. No standardized performance benchmark was supplied in this report, and the build has not been publicly released.

### Additional screenshot evidence (25 December)

The maintainer provided two unmodified gameplay screenshots from the Android prototype. The debug overlay reports **8.5 FPS** in [the Tiamat arena](2026-12-25-tiamat.png) and **21.6 FPS** in [the outdoor field](2026-12-25-field.png). Both show on-screen controls and visible game geometry. The field is substantially darker in the foreground than the sky; the HDR discrepancy remains under investigation. These are individual on-screen readings, not controlled averages, comparisons under matched conditions, or a performance guarantee.

## 5. Evidence and limits

- CPU AOT execution: observed on physical device.
- Interactive 3D combat: observed by maintainer.
- Thread stack failure: not reproduced in the specific 180-second test after the fix.
- Lighting: Tiamat exposure corrected in the reported 25 December internal test; field HDR discrepancy and broader rendering validation remain open.
- v1.32: not tested locally; no claim of support.
- FPS: scene-specific diagnostic readings (8.5 in Tiamat and 21.6 in the field on 25 December); no standardized benchmark or promise of 30 or 60 FPS.
- APK/install instructions: not published.
- Full game, saves across the campaign, long sessions and diverse devices: pending.

The repository is limited to documentation and illustrative development captures. Build reproducibility, source provenance, individual upstream licenses and safe release packaging are required before publishing implementation files or a runnable build.
