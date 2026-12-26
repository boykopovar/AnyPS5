# libSceSaveData.native

## add Unknown function info

- [sceSaveDataMount](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - not measured on a console: what the PS4 mount entry point returns for a mount structure it cannot read. It copies the structure with the checked guest copy and refuses an unreadable one with `SAVE_DATA_ERROR_PARAMETER`, the value `sceSaveDataSetupSaveDataMemory` already returns when its structure cannot be copied; that value is a chosen one, not taken from firmware or an SDK header. The directory name behind `dir_name` and the output `mount_result` are handled by `sceSaveDataMount3` and are not covered by this entry.
