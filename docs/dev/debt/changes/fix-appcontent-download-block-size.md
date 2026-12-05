# libSceAppContent

## change [sceAppContentAppParamGetString, sceAppContentDownloadDataGetBlockSize, sceAppContentGetRegion and sceAppContentRequestPatchInstall]

- [sceAppContentAppParamGetString, sceAppContentGetRegion and sceAppContentRequestPatchInstall](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - after their argument checks each passes its request to a service outside the module, whose answers are unknown, so they throw there. The checks follow firmware 13.42 `libSceAppContent.sprx` (read from disassembly, not measured on a console): `NOT_INITIALIZED` first, then `PARAMETER` for null `value`, null `region`, and null `text` or text longer than 255 bytes (`strlen`). Argument counts come from how each export forwards its registers. The type behind `region` and what `text` names are unknown.

## add Functional

- [sceAppContentDownloadDataGetBlockSize](../../../core/libs/prx/libSceAppContent/Export.cpp) reports the backing volume's allocation unit in bytes through the kernel filesystem query. Whether the console uses a fixed block size and how it handles missing mounts or inaccessible guest pointers are unmeasured. The `size_t*` output type follows `sceAppContentDownloadDataGetAvailableSpaceKb`, whose arguments are forwarded the same way in firmware 13.42.
