# Roadmap

This is an experimental research project. Milestones are evidence-based, not release dates.

## Completed / demonstrated
- [x] Feasibility study and selection of the PS4 → ARM64 path.
- [x] Full diagnostic AOT compilation of the PS4 v1.00 target.
- [x] Native guest CPU and Vulkan runtime initialization on the S25 Ultra.
- [x] First interactive 3D combat, HUD and control input.
- [x] Thread stack reuse validated in a 180-second diagnostic run.
- [x] Measured actual exposure and tone-mapping values with an on-device calibrated diagnostic.
- [x] Corrected Tiamat's minimum-clamped exposure by repairing the histogram range mismatch; retained dynamic adaptation (25 December internal test).

## P0 — graphics correctness
- [x] Reproduce and diagnose the Tiamat exposure failure.
- [ ] Trace the independent HDR-lighting discrepancy in the field when entering via direct transition versus checkpoint.
- [ ] Retest the Tiamat exposure correction across scenes, entry paths, and longer sessions.
- [ ] Compare IBL / SH image descriptors and subresource layouts.
- [ ] Verify overlapping images, detiling, copies, synchronization and content preservation.
- [ ] Identify invalid shader values and confirm the source; avoid permanent exposure-clamp shortcuts unless properly scoped.
- [ ] Validate equivalent scenes with reference images and multiple driver configurations.

Acceptance: recognizable, correctly lit Stage 1 scenes without diagnostic-only visual workarounds; no new GPU validation errors or stability regressions.

## P1 — runtime stability and reproducible tooling
- [ ] Resolve remaining missing AOT entries and unsupported operations based on actual execution.
- [ ] Review guest memory lifetime, thread reuse and synchronization behavior.
- [ ] Validate audio, menus, controls, saves and load transitions.
- [ ] Separate our original code/patches from generated and proprietary files.
- [ ] Document dependency revisions, prerequisites and reproducible build steps.
- [ ] Establish smoke tests and reproducible logging.

Acceptance: legally supplied game data builds locally; repeatable progress through multiple stages; no repeated allocator failures in long tests.

## P2 — performance
- [ ] Benchmark a fixed scene under documented resolution, driver and device temperature.
- [ ] Introduce optimized AOT builds and measure differences.
- [ ] Profile CPU/GPU time, submission overhead, memory and shader compilation.
- [ ] Test asynchronous rendering and memory optimizations incrementally.
- [ ] Compare against a compatible reference configuration using the same scene.

Acceptance: measured frame-time improvements with preserved gameplay and visual correctness. No target FPS promised yet.

## P3 — community compatibility
- [ ] Document version-specific differences, including v1.32, when independently verified.
- [ ] Collect test reports from users who own legitimate copies.
- [ ] Validate additional Snapdragon/Adreno configurations; distinguish unsupported drivers.
- [ ] Publish a reproducible, license-compliant build workflow once source and dependency audit is complete.
- [ ] Evaluate a user-facing Android launcher and packaging without bundling game content.

## Release gates
No public-ready claim until graphics, control, audio, longer gameplay and source/license provenance are verified. No copyrighted game packages, updates, executable dumps, generated game code, assets or private logs will be included in releases.
