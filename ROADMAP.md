# Roadmap

## Next steps at 720p

1. Capture CPU preparation, GPU execution and presentation waits on the same timeline. Compare matched attacks across alternating runs and record thermal state. The current mean is about 139 ms with reduced threading. A sustained 30 FPS requires about 33.3 ms per frame.
2. Preserve the Tiamat storm, final attack, ground geometry, shadows and exposure. Compare the opening field after Continue and a normal transition using the same camera and save.
3. Investigate the intermittent HUD-only start. Count failures even when those samples cannot provide valid combat timings.
4. Trace which targets depend on the output setting. Keep the 1280 × 720 reference path intact and report scene, HUD and output dimensions separately.

## Contributor tooling

- Extend Controller Lab coverage to additional gamepads, screen sizes and Android lifecycle events.
- Add synthetic tests for runtime services and independent shader math. Keep test fixtures free of title data.
- Document a reproducible local pipeline from independently prepared inputs to compatible runtime binaries. Track missing imports and indirect dispatch separately.
- Audit provenance and component licensing before expanding binary distribution.

## Compatibility milestones

Validate longer sessions, save and resume, audio synchronization, chapter transitions and additional Adreno devices. Keep v1.32 in a separate test matrix until its own compiler and runtime checks pass. Record the exact revision, device, driver and evidence for each milestone.
