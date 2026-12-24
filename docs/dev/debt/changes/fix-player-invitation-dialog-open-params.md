# libScePlayerInvitationDialog

## change [libScePlayerInvitationDialog]

- [libScePlayerInvitationDialog](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) simulates dialog completion without displaying UI or sending invitations, so `scePlayerInvitationDialogGetResult` reports `USER_CANCELED`. The param and 40-byte result layouts follow [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/main/src/SharpProspero/Interop/Dialog/PlayerInvitationDialog.cs) and the error codes the other common dialogs, not confirmed on a title.

## change [scePlayerInvitationDialogInitialize, scePlayerInvitationDialogOpen, scePlayerInvitationDialogTerminate]

- [scePlayerInvitationDialogInitialize, scePlayerInvitationDialogOpen, scePlayerInvitationDialogTerminate](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) (libScePlayerInvitationDialog) - the codes `NOT_INITIALIZED`, `ALREADY_INITIALIZED` and `ARG_NULL`, the order of the `Open` checks (param first) and the param checks behind `0x80B8000A` come from the firmware 13.42 module ([report](https://github.com/boykopovar/AnyPS5/pull/9815#issuecomment-6417937062): measured codes, disassembled checks). `Open` checks only those fields: the common dialog base param and the padding at `+0x3C` are not validated, as the report lists no check of them.

## change [scePlayerInvitationDialogGetResult and scePlayerInvitationDialogOpen]

- [scePlayerInvitationDialogGetResult and scePlayerInvitationDialogOpen](../../../core/libs/prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.cpp) return `ARG_NULL` (`0x80B8000D`) for unwritable or unreadable guest memory, including the send param and session id that `Open` follows, while preserving errno as a host safety fallback. The PS5 return value for these cases is unmeasured.
