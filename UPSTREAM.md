# Upstream acknowledgments and licensing

The project's experimental prototype builds on existing open-source work. The following revisions were recorded in the initial development study, not guaranteed to be the latest revisions.

| Project | Recorded revision | Role |
| --- | --- | --- |
| [Bloodborne Android Rebuild Tool](https://github.com/ducvd89/Bloodborne-android-rebuild-tool) | 6ebb33b | FEX/LLVM static lifting and AArch64 output |
| [Bloodborne-Android](https://github.com/ducvd89/Bloodborne-Android) | d975090 | ARM64 guest runtime, OS services, graphics integration |
| [shadPS4](https://github.com/shadps4-emu/shadPS4) | 620a7e1 | GNM/GCN-to-Vulkan renderer and texture cache |
| [Uncharted Android](https://github.com/eladharels/uncharted_android) | Reference only | Native Android runtime research |

Additional graphics references used during the study:
- [Recomp ABI specification](https://github.com/ducvd89/Bloodborne-android-rebuild-tool/blob/main/docs/RECOMP_ABI.md)
- [shadPS4 compatibility issue #2098](https://github.com/shadps4-compatibility/shadps4-game-compatibility/issues/2098)
- [faux123 Turnip driver 1.3.1](https://github.com/faux123/turnip-faux123-driver/releases/tag/v1.3.1)
- [whitebelyash Stable Turnip v2](https://github.com/whitebelyash/AdrenoToolsDrivers/releases/tag/stu_v2)

## Components and notices

The [compiler patch](patches/compiler.patch) and [runtime patch](patches/runtime.patch) are experimental modifications for this project, independent of the original releases. [Build instructions](BUILD.md) pin the base revisions. Keep the original authorship, license texts and notices with each component.

- Compiler by ducvd89 and contributors — [GPL v3 or later](licenses/compiler/LICENSE), [additional terms](licenses/compiler/ADDITIONAL_TERMS.md), [third-party notices](licenses/compiler/NOTICES) and [helper notice](licenses/compiler/helpers/NOTICE).
- Runtime by ducvd89 and contributors — [upstream license](licenses/runtime/LICENSE). Review per-file notices in the pinned source.
- [FEX](https://github.com/FEX-Emu/FEX) — [MIT notice](licenses/FEX-MIT.txt) for the vector string helper work.
- [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9) — [MIT notice](licenses/LibAtrac9-MIT.txt). A locally built library is used by the runtime probe.
- shadPS4 provides graphics integration and the aerolib symbol list used as a local input. Retain the upstream terms for those components.

No project-wide license is assigned here. Existing component licenses continue to apply. Do not redistribute proprietary game executables, assets, update packages or generated game-derived code. Keep these inputs local to a lawful copy.

All game trademarks and copyrighted content belong to their respective owners. This project is unofficial and acknowledgment does not imply endorsement or affiliation.
