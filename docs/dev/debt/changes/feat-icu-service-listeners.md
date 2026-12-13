# libSceIcu

## add Functional

- [ServiceListeners](../../../core/libs/prx/libSceIcu/ServiceListeners.cpp) (libSceIcu) - the ten `icu_68::EventListener` and `icu_68::ServiceListener` exports (`D0Ev`, `D1Ev`, `D2Ev`, `getStaticClassID`, and `getDynamicClassID`) delegate RTTI class IDs to ICU 78.1 ([servnotf.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/servnotf.cpp) and [serv.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp)) and release deleting-destructor allocations via `uprv_free_nid_postfix`. Assumes listeners are allocated with `uprv_malloc_nid_postfix` when invoked via deleting destructor. Unverified on a console. Closes when: compared with the console.
