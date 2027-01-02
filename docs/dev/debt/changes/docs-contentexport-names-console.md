# libSceContentExport

## add Unknown function info

- [sceContentExportFromData, sceContentExportFromDataWithThumbnail, sceContentExportGetProgress, sceContentExportValidateContents, sceContentExportFromFile, sceContentExportFromFileWithThumbnail, sceContentExportFromFileForSf, sceContentExportFromFileWithContentIdList, sceContentExportFromFileWithTitleIdList](../../../core/libs/prx/libSceContentExport/Export.cpp) (libSceContentExport) - a PS5 (firmware 11.60, payload process, two runs) loaded `libSceContentExport.sprx` with `dlopen`, which no earlier probe had loaded, and `dlsym` found all nine names and none for a made-up name, which matches the exports here. Nothing was called, so the arguments, the return codes, the state before `sceContentExportInit` and a title process (use not established) are not measured.
