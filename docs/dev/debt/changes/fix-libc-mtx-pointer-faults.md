# libc

## add Unknown function info

- [_Mtx_destroy and _Mtx_timedlock](../../../core/libs/prx/libc/src/Threads.cpp) (libc) raise `GuestFault_nid_no_patch` for a null or unreadable mutex handle pointer or slot, a null or unreadable xtime pointer, or a read-only slot, where the host would crash; this is Dinkumware-style code with no source to read here. A PS5 payload process (firmware 11.60, prototypes assumed, title use not established) took SIGSEGV on a null handle pointer, a null xtime and on unreadable (PROT_NONE) slots and xtime pointers in two runs; a read-only slot was not measured, while a pointer to a null slot did not fault. The console creates the missing mutex in `_Mtx_timedlock` and returns 0, which this code does not yet do; it reads the xtime before it resolves the slot, the console after. `_Mtx_destroy` marks the slot destroyed before it frees the mutex, so a fault leaves the mutex usable.
