# libSceSaveData.native

## change saves keep no icons, so the check never fills

- [sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - console icon buffer errors and size reporting are unmeasured. As in [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/ce74386283f559f2279a7c31416bcdc9359be0b3/src/core/libraries/save_data/savedata.cpp#L654-L659), the check reads the backup's `sce_sys/icon0.png` when requested and leaves the icon untouched when the file is absent. Another title's `titleId` returns `SAVE_DATA_ERROR_NOT_FOUND` because only the running title's saves are kept. Deleting a save also removes its backup in `_sd_backup/<dir name>`. On a PS4 Pro (firmware 10.71), another title's `titleId` returns `SAVE_DATA_ERROR_NOT_FOUND`, and the check and restore report that error after deletion ([run](https://github.com/boykopovar/AnyPS5/pull/12748#issuecomment-6499581390)).
