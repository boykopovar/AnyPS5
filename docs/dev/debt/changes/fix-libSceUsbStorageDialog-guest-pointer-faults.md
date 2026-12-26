# libSceUsbStorageDialog

## change the USB storage dialog runs the common-dialog state machine

- [libSceUsbStorageDialog](../../../core/libs/prx/libSceUsbStorageDialog/Export.cpp) (libSceUsbStorageDialog) - the USB storage dialog runs the common-dialog state machine without showing a UI and reports the dialog as canceled by the user (`COMMON_DIALOG_RESULT_USER_CANCELED = 1`). `sceUsbStorageDialogOpen` transitions to `RUNNING` (2), while `sceUsbStorageDialogUpdateStatus` and `sceUsbStorageDialogClose` transition to `FINISHED` (3) before returning results, matching other common dialogs in the repository. Firmware 13.42 checks only for null and accesses non-null pointers directly (read from disassembly, not measured on a console), so an inaccessible non-null pointer calls `GuestFault_nid_no_patch` here.

## remove `COMMON_DIALOG_ERROR_ARG_NULL` (`0x80B8000D`) instead
