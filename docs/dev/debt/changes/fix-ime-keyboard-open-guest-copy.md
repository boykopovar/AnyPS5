# libSceIme

## add Functional

- [sceImeKeyboardOpen](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - copies the 32-byte `KeyboardParam` through `GuestCopyIn_nid_no_patch` after the null check and before the user-id check, preserving host `errno`. An unmapped, page-straddling or otherwise unreadable parameter returns `0x80bc0031` (`ErrorInvalidAddress`) and opens no keyboard. The copied fields are not validated: a zeroed parameter still opens, as the existing keyboard tests do. Console fault behaviour on bad memory, and whether the console reads `handler`, `option` or the reserved bytes, are unmeasured.
