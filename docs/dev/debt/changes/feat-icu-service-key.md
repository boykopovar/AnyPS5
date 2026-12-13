# libSceIcu

## add Functional

- [ICUServiceKey](../../../core/libs/prx/libSceIcu/ServiceKey.cpp) (libSceIcu) - the sixteen `icu_68::ICUServiceKey` exports (`C1`/`C2`, `D0`/`D1`/`D2`, `getID`, `canonicalID`, `currentID`, `currentDescriptor`, `fallback`, `isFallbackOf`, `prefix`, `parsePrefix`, `parseSuffix`, `getStaticClassID`, `getDynamicClassID`) follow ICU 78.1 [serv.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp) over the 72-byte guest `ICUServiceKey` object and dispatch virtual `prefix`/`canonicalID`/`currentID` calls through the guest vtable. Null pointers or inaccessible guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
