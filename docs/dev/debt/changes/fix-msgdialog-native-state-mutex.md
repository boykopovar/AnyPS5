# libSceMsgDialog.native

## add Functional

- [libSceMsgDialog.native](../../../core/libs/prx/libSceMsgDialog.native/Export.cpp) (libSceMsgDialog.native) - whether the console serializes message dialog calls across threads or allows concurrent calls to overlap is unmeasured. Every export that reads or updates the dialog status, button result or modal dialog session takes one host mutex for the call so concurrent `Open`, `Close`, `GetStatus`, `UpdateStatus`, `GetResult` and `Terminate` calls observe one consistent dialog state. Closes when: measured on a PS5
