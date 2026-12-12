# libScePlayGo

## remove [scePlayGoSnapshot]

## add Functional

- [scePlayGoSnapshot](../../../core/libs/prx/libScePlayGo/Export.cpp) (libScePlayGo) - returns `0x80B20009` (`SCE_PLAYGO_ERROR_BAD_HANDLE`) for a handle other than 1 and 0 for handle 1 without writing `filename`, as [rps5e](https://github.com/keklick1337/rps5e/blob/7028192c3246/crates/ps5hle/src/playgo.rs#L711-L715) answers when there is nothing to dump, which is this host's case because every chunk is local. [pgo_stub](https://github.com/drakmor/pgo_stub/blob/c95dec777563/library.h#L130) instead defaults a null name to `/app0/playgo_snapshot.txt` and writes a dump. What the console writes, and whether it reads `filename` at all, is unmeasured, and the two references may not be independent. A title that parses the console's dump reads no file here.
