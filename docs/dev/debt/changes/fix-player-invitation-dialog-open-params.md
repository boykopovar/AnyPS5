# libScePlayerInvitationDialog

## change [libScePlayerInvitationDialog]

- [libScePlayerInvitationDialog](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) simulates dialog completion without displaying UI or sending invitations, so `scePlayerInvitationDialogGetResult` reports `USER_CANCELED`. The param and 40-byte result layouts follow [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/main/src/SharpProspero/Interop/Dialog/PlayerInvitationDialog.cs) and the error codes the other common dialogs, not confirmed on a title.

## change [scePlayerInvitationDialogInitialize, scePlayerInvitationDialogOpen, scePlayerInvitationDialogTerminate]

- [scePlayerInvitationDialogOpen base param](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) (libScePlayerInvitationDialog) - the common dialog base param is not validated. The [13.42 module report](https://github.com/boykopovar/AnyPS5/pull/9815#issuecomment-6417937062) stubbed the module's `CommonDialogUtil::Client` imports, so a check made there is unverified.

## change [scePlayerInvitationDialogGetResult and scePlayerInvitationDialogOpen]

- [scePlayerInvitationDialogGetResult and scePlayerInvitationDialogOpen](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) return `ARG_NULL` (`0x80B8000D`) for unwritable or unreadable guest memory, including the send param and session id that `Open` follows, while preserving errno as a host safety fallback. The PS5 return value for these cases is unmeasured.
