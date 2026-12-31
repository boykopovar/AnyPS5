# libSceMsgDialog.native

## change - only the user message dialogs that

- [libSceMsgDialog.native](../../../core/libs/prx/libSceMsgDialog.native/Export.cpp) - only the user messages listed in [libSceMsgDialog](libSceMsgDialog.md) wait for a player. Other dialogs and prompts that cannot open an overlay finish at `sceMsgDialogOpen`. The overlay also times out if no frame draws it within three seconds. An unseen prompt answers with its initial focus (No for type 7, Cancel for type 8, the first button otherwise). The fallback is a host policy and has no PS5 measurement. Before initialization, `sceMsgDialogGetResult` follows libSceMsgDialog. Terminate resets running or finished dialogs and returns `COMMON_DIALOG_ERROR_NOT_INITIALIZED` before initialization. Null arguments return `COMMON_DIALOG_ERROR_ARG_NULL`.
