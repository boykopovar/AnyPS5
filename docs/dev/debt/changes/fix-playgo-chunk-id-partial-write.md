# libScePlayGo

## change A chunk id list that `scePlayGoGetChunkId` cannot write leaves the count unchanged.

- [libScePlayGo](../../../core/libs/prx/libScePlayGo/Export.cpp) (libScePlayGo) - a non-null output that is unmapped or not writable returns `SCE_PLAYGO_ERROR_BAD_POINTER`, the code these exports return for a null output; this is a host-safety fallback and the console's answer is not measured. The output is checked after the handle, size, chunk-list, type and option checks, so in `scePlayGoGetEta`, `scePlayGoGetProgress`, `scePlayGoGetLocus`, `scePlayGoGetRequiredDisc` and the optional-chunk getters a bad chunk list, type or option is reported first. `scePlayGoGetChunkId` and `scePlayGoGetInstallChunkId` check writability on both outputs before writing either (and on `outEntries` when `outChunkIdList` is null), though a concurrent unmap or protection change between the check and copy can still partially write before failing.
