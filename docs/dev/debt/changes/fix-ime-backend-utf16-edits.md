# libSceImeBackend

## add Functional

- [sceImeBackendModeCaretPrevious, sceImeBackendModeCaretNext, sceImeBackendBackspaceCharacter and sceImeBackendDeleteCharacter](../../../core/libs/prx/libSceImeBackend/Export.cpp) (libSceImeBackend) - caret movement and deletion at a UTF-16 surrogate pair in the initial text are unmeasured on a PS5. The host follows [libSceIme](../../../core/libs/prx/libSceIme/Export.cpp) and moves across or deletes both units in one step. The caret index counts UTF-16 units.

## change [sceImeBackendGetString, sceImeBackendGetConvertString and sceImeBackendGetConfirmString]

- [sceImeBackendGetString, sceImeBackendGetConvertString and sceImeBackendGetConfirmString](../../../core/libs/prx/libSceImeBackend/Export.cpp) (libSceImeBackend) - the capacity limits, whether they include the terminator and how the console clips a UTF-16 surrogate pair are unmeasured. The host copies up to `capacity` UTF-16 units for GetString or 0x5a for the fixed-size getters, stopping before a pair that does not fit. The terminator takes one more unit.
