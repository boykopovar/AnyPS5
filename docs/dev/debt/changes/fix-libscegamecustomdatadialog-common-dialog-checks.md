# libSceGameCustomDataDialog

## change [sceGameCustomDataDialogInitialize]

- [sceGameCustomDataDialogInitialize](../../../core/libs/prx/libSceGameCustomDataDialog/Export.cpp) (libSceGameCustomDataDialog) - its two precondition answers are not measured on a console: `COMMON_DIALOG_ERROR_NOT_SYSTEM_INITIALIZED` before `sceCommonDialogInitialize` and `COMMON_DIALOG_ERROR_BUSY` while another common dialog is in use follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/b97bafa353d8/src/core/libraries/game_custom_data_dialog/game_custom_data_dialog.cpp#L612-L629) and this project's `libSceInvitationDialog`. A failed precondition leaves the status unchanged, and `sceGameCustomDataDialogTerminate` frees the common dialog system for the next dialog.
