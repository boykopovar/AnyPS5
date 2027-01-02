# libSceImeBackend

## add Functional

- [sceImeBackendEnterCharacter, sceImeBackendBackspaceCharacter and sceImeBackendDeleteCharacter](../../../core/libs/prx/libSceImeBackend/Export.cpp) - When an edit creates a CRLF line break, the host keeps the caret after the pair on insertion and before it on deletion. This follows the backend's existing caret movement across CRLF. Console behavior is unmeasured.
