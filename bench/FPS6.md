# FPS6 on the Galaxy S25 Ultra

**28 December 2026 · Stranger of Paradise: Final Fantasy Origin · CUSA29578 v1.00**

Adreno 830 · Turnip 26.2.3 · 1280 × 720 · full textures · `BB_READBACKS=2`

In the final Tiamat comparison, FPS6 averaged **14.64 FPS** and FPS5 averaged **14.45 FPS**. The median interval was 68.0 ms in both runs. The 95th percentile improved from 97.2 to 88.6 ms. Both had four intervals longer than 100 ms. These short samples do not establish a sustained speedup. The maintainer reported smoother play on the phone.

[Raw timings](fps6-720p.csv) · [Offline calculation](fps6.py) · [Technical history](../STATUS.md) · [Roadmap](../ROADMAP.md)

## Captures from the test runs

The arena images come from the same 160-interval sample as the 14.64 FPS result. Select a frame to view it at full resolution.

| [Arena entry · +18](../media/fps6/tiamat-1683.png) | [Combat · +80](../media/fps6/tiamat-1745.png) | [Whirlwind · +155](../media/fps6/tiamat-1820.png) |
| --- | --- | --- |
| [![Tiamat above the illuminated platform](../media/fps6/tiamat-1683.png)](../media/fps6/tiamat-1683.png) | [![Party attacking Tiamat](../media/fps6/tiamat-1745.png)](../media/fps6/tiamat-1745.png) | [![Whirlwind prompt and green effects](../media/fps6/tiamat-1820.png)](../media/fps6/tiamat-1820.png) |

[![Jack and the opening field in the FPS6 test](../media/fps6/field-3500.png)](../media/fps6/field-3500.png)

*Cornelia opening field, frame 3500 of `final_tut`. The timing window for this run starts later, at frame 5529. The [December 27 gameplay clip](../media/tiamat-720p.mp4) shows an earlier build.*

The four tracked shader files (`97abdddb`, `db175c88`, `5a0ee3b6`, `55bec1a6`) matched their reference SHA-256 digests in all ten published windows. The captures show lighting, ground geometry, effects and HUD. A matched comparison of the two ways of entering the field remains open.

## What changed

Antigravity extended the FPS5 shader mirror from five fixed addresses to graphics, compute and fetch shaders on GPU-written pages. This lets the CPU inspect shader code without first waiting for unrelated data on the same 4 KiB page. The game still needs the GPU's actual results, including frame-completion values at `0x1076a00c80` and `0x1076a01580`.

- **Synchronization.** The FPS6 profile sets `BB_FAULT_DRAIN=0`. The selected configuration also enables `BB_GPU_WRITES_IN_PLACE=1` and `BB_CONSTANTS_IN_PLACE=1` with `BB_GPU_WRITE_TWINS_MAX=262144` (256 KiB).
- **Rendering.** The serial profile uses `TU_DEBUG=sysmem` and keeps `BB_PREP_WORKERS`, `BB_DRAW_PIPE`, `BB_VK_RECORD_THREAD`, `BB_SUBMIT_AHEAD` and `BB_ASYNC_FENCES` at zero. It preserves the lighting and exposure corrections.
- **Diagnostics.** The FPS6 arena traces `fps6_diag` and `fps6_inpl_diag` contained zero readback waits attributed to `shadPS4:GpuComm`. Other threads still waited. Those diagnostics ran separately from the comparison below.

## Selected Tiamat timing windows

FPS5 here is the earlier **experimental** runtime. The December 27 reduced-threading run and the public Controller Lab APK are separate from this comparison. The FPS6 label describes a family of experiments, so the settings matter.

| Run | FPS | Mean ms | Median ms | p95 ms | Over 100 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| ab2_fps5 | 13.03 | 76.75 | 72.2 | 105.0 | 14 |
| ab2_fps6_twins | 14.21 | 70.36 | 68.1 | 93.4 | 3 |
| c1_fps6 | 13.27 | 75.38 | 76.0 | 102.6 | 9 |
| r2_fps5 | 14.20 | 70.41 | 70.0 | 94.5 | 2 |
| c2_fps6 | 13.28 | 75.30 | 75.1 | 101.3 | 9 |
| r3_fps5 | 14.45 | 69.20 | 68.0 | 97.2 | 4 |
| c3_fps6_clean | 11.54 | 86.63 | 84.6 | 124.5 | 30 |
| c3_fps6_256k | 14.64 | 68.32 | 68.0 | 88.6 | 4 |

- The 256 KiB setting with in-place writes appears in `ab2_fps6_twins` and `c3_fps6_256k`. The 512 KiB trials were `c1_fps6` and `c2_fps6`. The clean trial used the default 1 KiB threshold without in-place writes.
- GPU sensor `gpuss-0` rose from 42.6 to 52.3 °C in `r3_fps5` and from 46.5 to 52.3 °C in `c3_fps6_256k`. Attacks and starting temperatures varied. Treat the figures as observations on this phone.
- **Two unsuccessful arena attempts** have no complete timing window. FPS5 lost the Vulkan device during loading in `r1_fps5`. The parallel FPS6 experiment `fps6_prep` lost it during submission with two preparation workers, draw pipelining and a recording thread enabled together. These failures do not isolate a single cause.

## Field sessions and stability

| Run | FPS | Mean ms | Median ms | p95 ms | Over 100 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| fps6_tut | 17.28 | 57.86 | 59.7 | 65.8 | 1 |
| final_tut | 15.54 | 64.37 | 64.3 | 69.1 | 0 |

The scripted field sessions used a 260-second timeout and recorded 4,479 and 4,690 presentation timestamps. **Only the last 160 intervals of each session are summarized.** Neither log recorded `ErrorDeviceLost`. Both contain AOT fault messages near the end, followed by further frame presentations. Their impact remains unresolved. The field sessions preceded the final 256 KiB selection. A full tutorial completion check on the packaged build is still needed.

## Verify the numbers

Run `python bench/fps6.py` from the repository root. It reads the [1,600 intervals](fps6-720p.csv) using only the Python standard library. Each row contains a run name, one-based interval, ending presentation index and elapsed nanoseconds. The public file omits raw logs, device identifiers, saves and game data.

The isolated runner used scripted input, no audio or touch overlay, and no frame generation. Arena timing starts when the boss bar is detected. Each window contains 161 consecutive monotonic timestamps defining 160 intervals. FPS is 160 divided by elapsed seconds. To match the December 28 device analyzer, p95 uses sorted index 152 (zero-based) for 160 intervals. The [December 27 dataset](tiamat-720p.csv) used index 151. Compare runs within the same series.

The [build guide](../BUILD.md) describes the public tooling and private inputs. The downloadable APK is an input tester. It cannot reproduce these gameplay captures.
