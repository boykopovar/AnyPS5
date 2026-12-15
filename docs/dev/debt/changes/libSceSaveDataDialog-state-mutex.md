# libSceSaveDataDialog.native

## add Functional

- [libSceSaveDataDialog.native](../../../core/libs/prx/libSceSaveDataDialog.native/Export.cpp) (libSceSaveDataDialog.native) - every export that reads or writes the dialog state takes one host mutex for the whole call, so a second `sceSaveDataDialogInitialize`, `sceSaveDataDialogOpen` or `sceSaveDataDialogTerminate` racing the first observes the state the first stored and `sceSaveDataDialogGetResult` cannot report a mode, directory or caller context from a dialog that was replaced or terminated while it ran. Whether a console serializes these calls across threads, or allows a dialog call to be re-entered from another thread, is unmeasured.
