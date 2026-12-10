# libc

## add Unknown function info

- [libc++ `__shared_weak_count` guest pointer validation](../../../core/libs/prx/libc/src/LibcxxWeakCount.cpp) (libc) - console fault behavior for invalid guest control blocks or vtables is unverified; `lock` and `__release_weak` keep the alignment and `GuestWritable` control-block check and raw atomics, the final weak release copies the vtable once through `GuestCopyIn` and requires a non-null `onZeroSharedWeak`, and a rejected final release rolls `weakOwners` back while preserving `errno`.
