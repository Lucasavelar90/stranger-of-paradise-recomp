# Roadmap

## Next steps at 720p

1. **Check stability first.** Repeat the second tutorial, Soul Burst and movement after combat. Test longer sessions on the packaged FPS6 build. Record startup failures and Vulkan device losses even when no timing sample is possible.
2. **Isolate the parallel preparation failure.** Keep the serial path as a control. Vary preparation workers, the draw pipeline and the recording thread independently. Log driver, thermal state and the failing submission or fence wait.
3. **Find the remaining frame cost.** The [December 28 Tiamat sample](bench/FPS6.md) averaged 68.32 ms. Sustained 30 FPS needs about 33.33 ms. Measure CPU preparation, GPU execution, end-of-frame labels and presentation on one timeline. Preserve synchronization for actual GPU results.
4. **Protect rendering quality.** Check the Tiamat storm, final attack, ground, shadows and exposure. Compare the opening field after Continue and a normal transition with matched camera and save data. Track HUD-only starts and report scene, HUD and output dimensions separately.

## Contributor tooling

- Extend Controller Lab coverage to additional gamepads, screen sizes and Android lifecycle events.
- Add synthetic tests for runtime services and independent shader math. Keep test fixtures free of title data.
- Document a reproducible local pipeline from independently prepared inputs to compatible runtime binaries. Track missing imports and indirect dispatch separately.
- Audit provenance and component licensing before expanding binary distribution.

## Compatibility milestones

Validate longer sessions, save and resume, audio synchronization, chapter transitions and additional Adreno devices. Keep v1.32 in a separate test matrix until its own compiler and runtime checks pass. Record the exact revision, device, driver and evidence for each milestone.
