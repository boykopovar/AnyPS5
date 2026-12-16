# libSceAppContent

## add Functional

- [App metadata missing](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - a title whose `app0` has neither `sce_sys/param.json` nor `sce_sys/param.sfo` gets `SCE_APP_CONTENT_ERROR_PARAMETER` from `sceAppContentAppParamGetInt` (IDs 1-4) and `sceAppContentDownloadDataGetAvailableSpaceKb`, with the guest output untouched and host `errno` preserved, instead of the metadata parser's `std::runtime_error` terminating the host. The console's result for that state is unmeasured; the code is this export's established host-safety fallback. Present-but-unparseable metadata reaches the same catches: `sce_sys/param.json` containing `[]` throws at `ParamJsonParser.cpp:300`, and `sceAppContentAppParamGetInt` (IDs 1-4) and `sceAppContentDownloadDataGetAvailableSpaceKb` on `/download0` likewise return `SCE_APP_CONTENT_ERROR_PARAMETER` with the guest output untouched and `errno` preserved. That mapping is unverified against console behaviour; it is the same host-safety fallback.

## change [Download-data quota conversion]

- [Download-data quota conversion](../../../core/libs/prx/libSceAppContent/Export.cpp) - console handling of `downloadDataSize` values too large to represent in 64-bit KiB is unverified. The host model answers `SCE_APP_CONTENT_ERROR_PARAMETER` before writing the output or creating storage; the console's value for that state is unmeasured.
