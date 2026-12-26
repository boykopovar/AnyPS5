# libSceImeDialog

## remove The following pending declarations have unverified signatures and behavior

## add Unknown function info

- [sceImeDialogInitInternalWithSubInfo](../../../core/libs/prx/libSceImeDialog/Export.cpp) (libSceImeDialog) - the option-mask check (`0x80bc0015`) isn't modelled, as in `InitInternal` here, and the reading doesn't say which routine makes the `main` `0x80bc0016`/`0x80bc0017` checks that run after the `subInfo+0x10` read. Past that it opens the dialog as `sceImeDialogInit` does: 13.42 copies the 0x128-byte sub-info into the dialog and passes its `+0x10` to the request builder (`0x20b0`, `0x23a0`), which wasn't read, so the sub-info has no effect here. Closes when that builder is read. Takes `(param, ext, const void* subInfo)` ([13.42 reading](https://github.com/boykopovar/AnyPS5/issues/21837#issuecomment-6938945829), disassembly only); an open dialog returns `ErrorBusy`, then the parameter check it shares with `sceImeDialogInitInternal` (a null `param` gives `ErrorInvalidAddress`).
