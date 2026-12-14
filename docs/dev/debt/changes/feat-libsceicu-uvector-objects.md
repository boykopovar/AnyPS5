# libSceIcu

## add Functional

- [UVector and UStack objects](../../../core/libs/prx/libSceIcu/UVectorObject.cpp) build `icu::UVector` and `icu::UStack` in the guest's ICU 68.2 layout (40 bytes) with ICU 68.2 virtual tables, which have no RTTI records. The element array comes from `uprv_malloc` as in 68.2. The destructors read the count, the element array and the deleter once before they delete the elements, where 68.2 reads them again after each deleter call. Every other `UVector` and `UStack` member, `getDynamicClassID` included, still throws. Unverified on a console. Closes when: compared with the console.
