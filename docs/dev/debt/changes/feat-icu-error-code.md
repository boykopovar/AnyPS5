# libSceIcu

## add Functional

- [ErrorCode](../../../core/libs/prx/libSceIcu/ErrorCodeObject.cpp) (libSceIcu) - the seven `icu_68::ErrorCode` exports follow ICU 78.1 [errorcode.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/errorcode.cpp) over the 16-byte `UMemory`-derived vtable + `errorCode` layout, forwarding `errorName` through `u_errorName` and dispatching `assertSuccess` via guest vtable slot 2 (`handleFailure`). Null `ErrorCode`, null vtable/slot when failing, and inaccessible guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
