# libSceErrorDialog

## add Functional

- [the error host box](../../../core/libs/prx/libSceErrorDialog/Export.cpp) (libSceErrorDialog) - only with `ANYPS5_ERROR_DIALOG_HOST=1` and not on Apple builds. The box is shown with `SDL_ShowMessageBox` while the call holds the dialog lock, so the call and the status calls wait until a button is pressed. The text is the error dialog's message reduced to ASCII.
