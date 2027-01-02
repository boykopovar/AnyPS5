# libc

## add Functional

- [_Stolx, _Stollx, _Stoulx and _Stoullx](../../../core/libs/prx/libc/src/DinkumwareInternals.cpp) (libc) - writing to an inaccessible end or error output throws `std::invalid_argument`. When a second sign or whitespace follows a sign, `_Stolx` and `_Stollx` write the end pointer if supplied and leave the error output untouched. Console behavior on inaccessible outputs and the rejected-sign rule in other SDKs are unverified. Floating-point and `__sce_v2` parsers in the same file still write outputs directly.
