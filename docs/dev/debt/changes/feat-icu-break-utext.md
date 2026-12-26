# libSceIcu

## remove qQMUbG5L6oE

## add Data and C break iteration

- [UText break input](../../../core/libs/prx/libSceIcu/BreakIterator.cpp) (libSceIcu) now supports `ubrk_setUText` and `ubrk_refreshUText`. The [adapter](../../../core/libs/prx/libSceIcu/UTextAccess.cpp) preserves guest callbacks and native indices across the read-only clones used by pinned ICU [ubrk.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ubrk.cpp) and [rbbi.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/rbbi.cpp). Guest faults cover null iterator or status pointers, a null set input and an absent clone callback or callback table. Refresh requires equivalent backing text. The old provider must still map its saved chunk offset to a native index and run its close callback during replacement. Providers that read the old backing in those callbacks must keep it available until refresh returns. The console ABI, malformed provider behavior and allocation failures have not been compared on hardware.
