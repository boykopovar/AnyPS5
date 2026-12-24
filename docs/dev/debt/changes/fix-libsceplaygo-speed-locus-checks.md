# libScePlayGo

## add Unknown function info

- [scePlayGoSetInstallSpeed, scePlayGoPrefetch](../../../core/libs/prx/libScePlayGo/Export.cpp) (libScePlayGo) - the answers for an invalid speed or locus are not measured on a console. A speed outside 0 to 2 returns `SCE_PLAYGO_ERROR_BAD_SPEED`, as [pgo_stub](https://github.com/drakmor/pgo_stub/blob/c95dec777563/library.cpp#L1010-L1023) and [rps5e](https://github.com/keklick1337/rps5e/blob/7028192c3246/crates/ps5hle/src/playgo.rs#L470-L480) do; [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/8d50471b7dc141dd700b51276b8edd1f293bce26/src/core/libraries/playgo/playgo.cpp#L318-L335) (PS4) returns `SCE_PLAYGO_ERROR_INVALID_ARGUMENT`. A minimum locus other than 0, 2 or 3 returns `SCE_PLAYGO_ERROR_BAD_LOCUS`, as all three do, after the chunk list is checked, as in pgo_stub; rps5e checks the locus before the chunk ids. Closes when: measured on a PS5
