# libc

## add Functional

- [Unversioned std::iostream_category](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc and libSceLibcInternal, NID `V23qt24VPVs`) - both modules return the same static guest object. The name, derivation from `_Generic_error_category` and message follow [Dinkumware system_error](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/system_error#L569-L590). Error 1 yields "iostream stream error" and other values use the generic category’s text. The guest vtable uses the generic category’s slot order, condition mapping and equivalence checks. Its deleting destructor throws `std::invalid_argument` because the object is static. The console layout, RTTI, identity across modules and deletion behavior are unverified.
