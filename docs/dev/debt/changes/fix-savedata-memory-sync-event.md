# libSceSaveData.native

## change [sceSaveDataSyncSaveDataMemory](

- [sceSaveDataSyncSaveDataMemory](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - in-memory saves reach the disk on every write, so a sync checks that the memory exists and then reports event type 3 with the directory name `sce_sdmemory` (`sce_sdmemory1` and up for the other slots), as shadPS4 (PS4) and KytyPS5 do. Not measured on a console: when the event arrives, option 1 (blocking), which posts no event here as in KytyPS5 while shadPS4 posts one for every option, option values above 1, which are treated as 0, the reserved bytes, and how many events wait for a title that never polls: here the newest 1,024.
