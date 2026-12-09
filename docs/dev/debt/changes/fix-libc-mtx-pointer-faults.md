# libc

## add Unknown function info

- [_Mtx_destroy and _Mtx_timedlock](../../../core/libs/prx/libc/src/Threads.cpp) (libc) raise `GuestFault_nid_no_patch` for an unreadable non-null mutex handle slot or xtime pointer, or a read-only slot, where the host would crash; this is Dinkumware-style code with no source to read here, and the console was not measured for these pointers. A null handle pointer in `_Mtx_destroy` and a null xtime in `_Mtx_timedlock` keep throwing `invalid_argument`: a PS5 payload process (firmware 11.60) faulted on a null handle pointer in `_Mtx_trylock`, which is unmeasured for these two. `_Mtx_destroy` marks the slot destroyed before it frees the mutex, so a fault leaves the mutex usable.
