# libSceContentExport

## change [sceContentExportDataProvideFunction, sceContentExportFree, sceContentExportFrom and sceContentExportMalloc]

- [sceContentExportDataProvideFunction, sceContentExportFree, sceContentExportFrom and sceContentExportMalloc](../../../core/libs/prx/libSceContentExport/Export.cpp): their signatures remain unresolved; these names have no matching exports in the supplied module's C or assembly listing. On firmware 13.60 a dlsym on the loaded module returns null for sceContentExportMalloc and sceContentExportFree as well; the host declares both, and calling either throws. On the same console sceContentExportTerm, sceContentExportFinish and sceContentExportCancel answer 0x809d3004 before a session; the host gives that answer for sceContentExportTerm while the library is not initialized, but sceContentExportFinish and sceContentExportCancel throw.

# libSceNpManager

## add Unknown function info

- [sceNpAsmClientInitialize](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - on firmware 13.60 the module cannot load into a payload process: sceNpManagerPrxStart fails inside sceNpAsmClientInitialize with 0x80940004 and dlopen returns null, so no payload probe on that firmware can measure any libSceNpManager export; that needs a probe inside a title process or a reading of the module.
