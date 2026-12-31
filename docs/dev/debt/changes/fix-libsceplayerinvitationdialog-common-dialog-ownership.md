# libScePlayerInvitationDialog

## change [scePlayerInvitationDialogInitialize, scePlayerInvitationDialogTerminate]

- [scePlayerInvitationDialogInitialize, scePlayerInvitationDialogTerminate](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) - `Initialize` keeps `ALREADY_INITIALIZED` first, then takes the common dialog system through `CommonDialogAcquire_nid_no_patch` and returns `BUSY` (`0x80B80008`) when the system is initialized and that acquire fails; `Terminate` releases ownership it took. Native ownership and the precedence of `ALREADY_INITIALIZED` versus `BUSY` when both conditions hold remain unverified. The [13.42 module report](https://github.com/boykopovar/AnyPS5/pull/9815#issuecomment-6417937062) observed `BUSY` before initialization with the common system in use, and `ALREADY_INITIALIZED` with the use-query stub set to 0; it did not test the combined condition. Matching [libSceInvitationDialog](libSceInvitationDialog.md), not measured on a console.

# libSceCommonDialog

## change [sceCommonDialogIsUsed]

- [sceCommonDialogIsUsed](../../../core/libs/prx/libSceCommonDialog/Export.cpp) (libSceCommonDialog) - reports whether a common dialog holds the system, like shadPS4's `g_isUsed`. [libSceInvitationDialog](libSceInvitationDialog.md) and [libScePlayerInvitationDialog](libScePlayerInvitationDialog.md) take and free it through `CommonDialogAcquire_nid_no_patch` and `CommonDialogRelease_nid_no_patch`, so a dialog of another library that is in use is not seen. Not measured on a console.

# libSceInvitationDialog

## change [sceInvitationDialogInitialize, sceInvitationDialogTerminate]

- [sceInvitationDialogInitialize, sceInvitationDialogTerminate](../../../core/libs/prx/libSceInvitationDialog/Export.cpp) (libSceInvitationDialog, PS4) - `Initialize` returns `NOT_SYSTEM_INITIALIZED` before `sceCommonDialogInitialize`, then `ALREADY_INITIALIZED`, then `BUSY` while another dialog holds the common dialog system, in [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/2cdefaa1298c6e4ece6c74bd84e90f3906282d51/src/core/libraries/invitation_dialog/invitation_dialog.cpp)'s order, and `Terminate` frees the system. [libScePlayerInvitationDialog](libScePlayerInvitationDialog.md) also takes the system through [libSceCommonDialog](libSceCommonDialog.md); the other common dialogs neither return `BUSY` because of it nor make it return `BUSY`. Not measured on a console.
