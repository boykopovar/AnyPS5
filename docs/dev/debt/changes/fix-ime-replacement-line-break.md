# libSceIme

## change [sceImeSetCaret and sceImeSetText]

- [sceImeSetCaret and sceImeSetText](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - when a title places the caret inside a UTF-16 surrogate pair or a CRLF line break, or replaces text around an existing caret, the host advances the caret past the pair so typing cannot split it. The host treats both pairs as one step for arrow keys and deletion. The console's choice of caret position is unmeasured.
