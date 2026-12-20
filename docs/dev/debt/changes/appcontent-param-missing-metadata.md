# libSceAppContent

## add Functional

- [App metadata missing](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - a title whose `app0` has neither `sce_sys/param.json` nor `sce_sys/param.sfo`, or whose present metadata cannot be parsed, gets `SCE_APP_CONTENT_ERROR_PARAMETER` from `sceAppContentAppParamGetInt` (IDs 1-4) and `sceAppContentDownloadDataGetAvailableSpaceKb`, with the guest output untouched and host `errno` preserved, instead of the metadata parser's exception terminating the host. The console's result for these states is unmeasured; the code is this export's established host-safety fallback.

## change [Download-data quota conversion]

- [Download-data quota conversion](../../../core/libs/prx/libSceAppContent/Export.cpp) - console handling of `downloadDataSize` values too large to represent in 64-bit KiB is unverified. The host model answers `SCE_APP_CONTENT_ERROR_PARAMETER` before writing the output or creating storage; the console's value for that state is unmeasured.
