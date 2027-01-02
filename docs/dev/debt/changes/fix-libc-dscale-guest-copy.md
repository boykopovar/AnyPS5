# libc

## add Functional

- [_Dscale, _FDscale, _Dunscale and _FDunscale](../../../core/libs/prx/libc/src/MathExact.cpp) (libc) read the value and write the value and exponent with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`, as `_LDscale` and `_LDunscale` do, so an unreadable value or an output that can't be written throws `std::invalid_argument` with `errno` unchanged. This is a host-safety fallback; the console's behaviour for an inaccessible pointer is not measured. A zero, infinite or NaN value is still not written back, and `_Dunscale` and `_FDunscale` still write a zero exponent for it. When only the value can't be written, `_Dunscale` and `_FDunscale` have already stored the exponent before they throw, as `_LDunscale` does.
