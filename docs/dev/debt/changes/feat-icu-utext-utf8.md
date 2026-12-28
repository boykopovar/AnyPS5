# libSceIcu

## add Functional

- [UTF-8 UText provider](../../../core/libs/prx/libSceIcu/UTextAccess.cpp) (libSceIcu) - `utext_openUTF8` now supplies the UTF-8 provider missing from the original UChar-only implementation. A guest `UText` exposes System V callbacks and native byte offsets. The pinned ICU 78.1 provider owns its private chunk storage, while guest memory hooks supply the outer object and deep copies of the input. Private buffers, allocator call sequences and malformed-input behavior have not been compared with the console's ICU 68.2.
