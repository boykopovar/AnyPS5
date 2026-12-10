# libSceIme

## add Functional

- [sceImeOpen, sceImeSetText and sceImeUpdate text buffers](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - `inputTextBuffer` and `work` are probed with `GuestWritable_nid_no_patch` for exactly the UTF-16 units a call writes, terminator included, before any store; an unwritable destination returns `0x80BC0031` (`ErrorInvalidAddress`) with host `errno` preserved, the session text, caret and events unchanged and, on `sceImeOpen`, no keyboard or panel claimed. Console fault behaviour on unwritable memory is unmeasured.
