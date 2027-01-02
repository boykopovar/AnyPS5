# libSceIcu

## add Functional

- [Converter callback getters and locale keywords](../../../core/libs/prx/libSceIcu/ConverterCallbacks.cpp) (libSceIcu) - `ucnv_getFromUCallBack` and `ucnv_getToUCallBack` report the pair the matching setter installed, and [`uloc_openKeywords`](../../../core/libs/prx/libSceIcu/KeywordList.cpp) forwards to the bundled ICU 78 with the guest default locale for a null ID. Locale IDs of 64 KiB or more are rejected. Console behavior is unverified. Closes when: compared with a console.
