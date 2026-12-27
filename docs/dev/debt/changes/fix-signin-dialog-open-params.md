# libSceSigninDialog

## change SceSigninDialogResult layout

- [sceSigninDialogOpen, sceSigninDialogGetResult](../../../core/libs/prx/libSceSigninDialog/Export.cpp) (libSceSigninDialog) - not measured on a console. The `0x8135000x` error codes follow the PS4 header of [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/f48aa83676/src/core/libraries/signin_dialog/signindialog_error.h). The 16-byte parameter (size, user ID, two reserved words), the 16-byte result, and the checks and their order, follow [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e/src/libs/dialog.cpp#L271-L384); [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b1/src/SharpProspero/Interop/Dialog/SigninDialog.cs) has both layouts. Any user the user service does not list as logged in is refused. PPSA01494, PPSA30839 and PPSA31162 pass a zeroed 16-byte result and compare its first word with 1. Closes when: measured on a PS5

## change returning `COMMON_DIALOG_ERROR_ARG_NULL` for an unwritable result pointer

- [sceSigninDialogGetResult](../../../core/libs/prx/libSceSigninDialog/Export.cpp) - returning `0x81350003` for an unwritable result pointer is a host-safety fallback with console behavior unmeasured.

## change returning COMMON_DIALOG_ERROR_ARG_NULL (0x80B8000D) for unmapped

- [sceSigninDialogOpen](../../../core/libs/prx/libSceSigninDialog/Export.cpp) (libSceSigninDialog) - returning `0x81350003` for unmapped or unreadable parameter pointers is a host-safety fallback; whether console hardware faults or returns an argument error on unmapped memory is unmeasured.
