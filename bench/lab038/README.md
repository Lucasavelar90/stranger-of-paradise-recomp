# Castle performance at 1280 × 720

Galaxy S25 Ultra, Adreno 830, full textures, a fixed view of the throne room and an isolated save copy. The Antigravity graphics corrections remained enabled. Each row compares two conditions within one run. The FPS values use frame delivery intervals before Android composition.

| Profile and order | Control FPS | Test FPS | Change | Control → test P95 (ms) | Faster groups |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Performance BAAB](Castelo-43-BAAB.csv) | 17.41 | 19.28 | +10.7% | 77.69 → 70.29 | 13/13 |
| [Performance ABBA](Castelo-43-rev43.csv) | 17.15 | 18.57 | +8.3% | 78.30 → 71.56 | 12/12 |
| [Balanced ABBA](Castelo-43-half43.csv) | 17.12 | 18.23 | +6.4% | 79.36 → 75.49 | 11/12 |

A disables variable rate shading (VRS). B enables the tested variant. Both use Turnip sysmem, one preparation worker and a 30 FPS cap. Each group contains four blocks of 24 passes. Discard the first four samples per block, capture intervals and incomplete groups. The CSVs contain group means. P95 and overall FPS were computed from individual intervals before grouping. The first two runs retained 466/463 and 429/428 control/test intervals.

**Limits of the comparison.** The app's Original setting uses automatic driver selection. This controlled test holds driver mode fixed, so the percentages cannot predict an exact gain over the launcher default. A separate run at a 525 MHz GPU ceiling measured 17.94 FPS without the wrapper and 18.36 with it. Temperature, camera motion and scene complexity matter. The 30 FPS target allows 33.33 ms per frame.

## Visual tradeoff

| Original | Balanced | Performance |
| --- | --- | --- |
| ![Original stairs](../../media/lab038/Castelo-43-original.png) | ![Balanced stairs](../../media/lab038/Castelo-43-equilibrado.png) | ![Performance stairs](../../media/lab038/Castelo-43-desempenho.png) |

Both opt-in modes keep 720p render targets and use 2 × 2 shading for six selected geometry shaders. Lighting uses 2 × 1 in Balanced and 2 × 2 in Performance for two selected shaders. Check the edge of each step. [Download the full comparison in Portuguese](https://github.com/Lucasavelar90/stranger-of-paradise-recomp/releases/download/v0.3.8-lab/Castelo-0.3.8-S25.html).

## Evidence and earlier work

- [Presentation and cinematic timing in 0.3.6](Castelo-0.3.6-S25.md) and [thermal limits in 0.3.7](Castelo-0.3.7-S25.md).
- [CPU/GPU waits](Castelo-esperas-037.md), [synchronization](Castelo-sync38.md), [shader profiling](Resultados-39.md), [copies](Resultados-40.md) and [single-sample specialization](Resultados-42.md). These Portuguese notes describe intermediate builds.
- [Final frequency windows](Castelo-43-frequencias.csv), [synchronization samples](Castelo-sync43.csv), [earlier Tiamat runs](Tiamat-FPS8-S25.csv) and [compute workloads](Tiamat-compute-rodadas.csv). CSV files use semicolon separators and decimal commas.
- The castle video uses the 0.3.8 native libraries in a separate on-device presentation harness. Frame timestamps determine playback speed. The field clip is an Android screen recording with the counter and touch overlay. Both are silent. Encoded video frame rates include repeated frames and do not measure game performance.
