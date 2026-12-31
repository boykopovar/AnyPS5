# libc

## add Functional

- [_Dint, _FDint, _Dnorm, _FDnorm, _Poly, _FPoly and the std::__sce_v2 _Dscale, _Dunscale and _Exp family](../../../core/libs/prx/libc/src/MathExact.cpp) (libc) read the value or coefficient table and write the results with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`, so an unreadable input or an output that can't be written throws `std::invalid_argument` with `errno` unchanged. This is a host-safety fallback; the console's behaviour for an inaccessible pointer is not measured. A value that does not change is not written back. When only the value can't be written, the `_Dunscale` forms have already stored the exponent before they throw.
