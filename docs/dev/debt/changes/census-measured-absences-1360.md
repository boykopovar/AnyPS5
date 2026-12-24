# libSceContentExport

## change [sceContentExportDataProvideFunction, sceContentExportFree, sceContentExportFrom and sceContentExportMalloc]

- [sceContentExportDataProvideFunction, sceContentExportFree, sceContentExportFrom and sceContentExportMalloc](../../../core/libs/prx/libSceContentExport/Export.cpp): their signatures remain unresolved; these names have no matching exports in the supplied module's C or assembly listing. On firmware 13.60 a dlsym on the loaded module returns null for sceContentExportMalloc and sceContentExportFree as well, so the host implementations answer calls the console module does not export; sceContentExportTerm, sceContentExportFinish and sceContentExportCancel answer 0x809d3004 before a session.

# libSceNpManager

## add Unknown function info

- [sceNpAsmClientInitialize](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - on firmware 13.60 the module cannot load into a payload process: sceNpManagerPrxStart fails inside sceNpAsmClientInitialize with 0x80940004 and dlopen returns null, so no payload probe can measure any libSceNpManager export and the entries above stay disassembly- or Orbital-derived until a title-side or dump reading exists.