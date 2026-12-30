# libSceImeBackend

## add Functional

- [sceImeBackendModeCaretPrevious, sceImeBackendModeCaretNext, sceImeBackendBackspaceCharacter and sceImeBackendDeleteCharacter](../../../core/libs/prx/libSceImeBackend/Export.cpp) (libSceImeBackend) - caret movement and deletion at a UTF-16 surrogate pair in the initial text are unmeasured on a PS5. The host follows [libSceIme](../../../core/libs/prx/libSceIme/Export.cpp) and moves across or deletes both units in one step. The caret index counts UTF-16 units.
