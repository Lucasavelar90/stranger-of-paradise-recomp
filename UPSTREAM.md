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

## License approach

This repository starts with project documentation, not source code or a release. The compiler/runtime forks include GPL-family upstream software; respect the exact applicable license and notices of every component. Before importing source, verify the original license at the pinned revision, preserve its copyright and source obligations, and choose a compatible license for each original contribution. Review third-party libraries and drivers separately.

No blanket license is granted for material the project does not own. Do not redistribute the proprietary executable, game assets, update packages or generated game-derived code. A game-derived build must be constructed locally from a lawful copy. Do not confuse open-source tooling with permission to distribute the game.

All game trademarks and copyrighted content belong to their respective owners. This project is unofficial, and acknowledgment does not imply endorsement or affiliation.
