# libc

## add Functional

- [_Stolx, _Stollx, _Stoulx and _Stoullx](../../../core/libs/prx/libc/src/DinkumwareInternals.cpp) (libc) - inaccessible end and error outputs throw `std::invalid_argument`. Console behavior on inaccessible outputs and the rejected-sign rule in other SDKs are unverified. Floating-point and `__sce_v2` parsers in the same file still write outputs directly.
