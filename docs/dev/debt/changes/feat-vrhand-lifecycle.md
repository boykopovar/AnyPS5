# libSceVrHand

## change sceVrHandFinalize

- [sceVrHandGetMesh and sceVrHandGetResult](../../../core/libs/prx/libSceVrHand/Export.cpp) (libSceVrHand) - take `(param, out)` and make the checks of firmware 13.42's [reading](https://github.com/boykopovar/AnyPS5/issues/21881#issuecomment-6951072734) (disassembly only, not measured on a console): before initialization `0x8a870001`; then `0x8a870006` for a null `param` or output, a 32-bit size at `param+0x0` other than `0x18` (GetMesh) or `0x30` (GetResult), or a hand above 1 (`param+0x4` for GetMesh, `param+0x18` for GetResult). Past the checks GetMesh generates the mesh from the module's own tables and GetResult copies and transforms the hand's latest frame through two unnamed imports; neither was read to its end, so both throw. An unreadable `param` answers `0x8a870006`, a host-safety fallback.

## add Functional

- [sceVrHandFinalize, sceVrHandInitialize, sceVrHandStart and sceVrHandStop](../../../core/libs/prx/libSceVrHand/Export.cpp) (libSceVrHand) - lifecycle state transitions, parameter record validation, and start/stop controls are implemented according to firmware 13.42 disassembly (`libSceVrHand.sprx` sha256 `8d211358c9e9a632d7289d7a5dcbb73ec3193a734cea20caa7ee4111d7295dcc`).
