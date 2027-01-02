# libc

## add Functional

- [std::_Execute_once](../../../core/libs/prx/libc/src/CxxAbiSupport.cpp) (libc) reads and writes the guest `once_flag` with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`, so an unmapped, guard-page or read-only flag returns `1` without running the callback instead of faulting the host; a waiting caller that finds the flag unreadable returns `1` without running the callback, and a successful callback whose final flag write fails returns `1` with the flag still unset so the next caller retries. This is a host-safety fallback; the console's behaviour for those inputs is not measured. The flag is treated as a 4-byte `int`, as the Dinkumware `_Call_once` in this tree does, while newer Microsoft STL declares `once_flag` with a pointer-sized `void* _Opaque`; the console layout is unverified. Closes when: compared with the console.
