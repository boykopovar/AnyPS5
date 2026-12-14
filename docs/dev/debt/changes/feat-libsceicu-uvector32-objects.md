# libSceIcu

## add Functional

- [UVector32 objects](../../../core/libs/prx/libSceIcu/UVector32Object.cpp) build `icu::UVector32` in the guest's ICU 68.2 layout (32 bytes) with the ICU 68.2 virtual table, which has no RTTI record. The element array comes from `uprv_malloc` as in 68.2, including the zero-length array an initial capacity above `INT32_MAX / 4` gets. Every other `UVector32` member, `getDynamicClassID` included, still throws. Unverified on a console. Closes when: compared with the console.
