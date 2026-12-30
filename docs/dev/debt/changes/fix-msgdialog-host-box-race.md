# libSceMsgDialog

## change [the host message box]

- [the host message box](../../../core/libs/prx/libSceMsgDialog/src/HostMessageBox.cpp) (libSceMsgDialog) - only with `ANYPS5_MSG_DIALOG_HOST=1` and not on Apple builds. The box is shown with `SDL_ShowMessageBox` on the thread that calls `sceMsgDialogOpen`, so that call waits until a button is pressed, as the host confirmation of libSceSystemService does. The game cannot dismiss the open OS box; if `sceMsgDialogClose` or `sceMsgDialogTerminate` runs while it waits, the late host-box return leaves the dialog state, button id and overlay untouched. The gamepad does not answer while the box is open. A closed box with no choice answers the cancel button, or the first button.
