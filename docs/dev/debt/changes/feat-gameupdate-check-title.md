# libSceGameUpdate

## remove [sceGameUpdateCheckTitle]

## add Silent stubs

- [sceGameUpdateCheckTitle](../../../core/libs/prx/libSceGameUpdate/Export.cpp) (libSceGameUpdate) - `(int requestId, int title, GameUpdateCheckResult* result)` follows firmware 13.42's checks in order ([reading](https://github.com/boykopovar/AnyPS5/issues/21871#issuecomment-6942828554)): id `<= 0` gives `0x80412805`, `title == -1` or null result `0x80412803`, result size other than `0x30` `0x80412804`, then not initialized `0x80412801` and unknown request `0x80412805`. With debug key `0x0c44671a5fb18a34` bit 0 set it answers `found` = bit 1, `addcont_found` = bit 2 and version `99.999.999` when `found`; otherwise no patch service is asked and it answers no update like `sceGameUpdateCheck`, though the console's no-client `0x80412809` and service error map are not modelled. An aborted request gives `0x80412807`; an unreadable or unwritable result gives `0x80412803`, a host-safety fallback. Not measured on a console.
