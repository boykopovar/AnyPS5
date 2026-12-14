# libSceIcu

## add Functional

- [UTF-8 UText provider](../../../core/libs/prx/libSceIcu/UTextAccess.cpp) (libSceIcu) - not compared on a console. `utext_openUTF8` and its provider are ported from ICU 68.2's `utext.cpp`, whose UTF-8 provider 78.1 keeps unchanged, so the test compares every result, the chunk fields and the chunk contents of the guest `UText` with the bundled 78.1 provider. Ill-formed UTF-8 is decoded by the bundled `utf8_nextCharSafeBody`, `utf8_prevCharSafeBody` and `utf8_back1SafeBody`, which match 68.2. Its two 240-byte chunk buffers live in the `UText`'s extra space, so a guest-provided `UText` gets them from the guest heap through `utext_setup`. A null status faults as in ICU. As in ICU, `utext_extract` on a NUL-terminated text whose length is not known yet reads up to three bytes before the string.
