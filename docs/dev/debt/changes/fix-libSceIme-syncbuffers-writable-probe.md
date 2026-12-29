# libSceIme

## add Functional

- [sceImeOpen, sceImeSetText and sceImeUpdate text buffers](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - `inputTextBuffer` and `work` are probed with `GuestWritable_nid_no_patch` for the UTF-16 units a call writes, terminator included, and written through `GuestCopyOut_nid_no_patch` with host `errno` preserved. A refused probe or copy returns `0x80BC0031` (`ErrorInvalidAddress`) with no event queued: `sceImeOpen` claims no keyboard or panel, `sceImeSetText` and edits leave the session text and caret unchanged (including when a filter lengthens an edit past a writable page), and a failed copy makes a best-effort `GuestCopyOut_nid_no_patch` rollback of bytes already written. If a concurrent mapping change makes pages holding the previous bytes unwritable during a mid-copy failure, those pages cannot be restored and can retain a partial write. Console fault behaviour on unwritable memory is unmeasured. Closes when: measured on a PS5.
