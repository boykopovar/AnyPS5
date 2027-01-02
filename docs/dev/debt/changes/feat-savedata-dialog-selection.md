# libSceSaveDataDialog.native

## change shows no UI and ignores progress values

- [libSceSaveDataDialog.native](../../../core/libs/prx/libSceSaveDataDialog.native/Export.cpp) shows no UI and ignores progress values. Console timing, selection and parameter size checks are unmeasured. Mode 5 runs until closed (Skyrim PPSA03747). Other modes immediately return button 1 and the first nonempty directory. Mode 1 prefers an exact `ANYPS5_SAVEDATA_DIALOG_DIR` match when offered. As in shadPS4, Close and progress updates return `SAVE_DATA_DIALOG_ERROR_NOT_RUNNING` outside a running dialog. GetResult checks `SAVE_DATA_DIALOG_ERROR_NOT_FINISHED` before output pointers. Terminate closes running dialogs. ProgressBarInc and ProgressBarSetValue reject nonzero targets, and SetValue rejects rates above 100 with `SAVE_DATA_DIALOG_ERROR_PARAM`. Open does not validate the parameter size.
