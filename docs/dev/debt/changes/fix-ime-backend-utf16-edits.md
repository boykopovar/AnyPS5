# libSceImeBackend

## add Functional

- [sceImeBackendModeCaretPrevious and sceImeBackendModeCaretNext](../../../core/libs/prx/libSceImeBackend/Export.cpp) (libSceImeBackend) - caret movement across a UTF-16 surrogate pair in the initial text is unmeasured on a PS5. The host follows [libSceIme](../../../core/libs/prx/libSceIme/Export.cpp) and moves across both units in one step. The caret index counts UTF-16 units.
