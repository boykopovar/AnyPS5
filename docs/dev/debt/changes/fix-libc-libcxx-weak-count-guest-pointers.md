# libc

## add Unknown function info

- [libc++ `__shared_weak_count` guest pointer validation](../../../core/libs/prx/libc/src/LibcxxWeakCount.cpp) (libc) - console fault behavior for invalid guest control blocks, vtables, or non-executable `onZeroSharedWeak` callbacks is unverified; `lock` and `__release_weak` keep the alignment and `GuestWritable` control-block check and raw atomics; only the final weak release reads the vtable through `GuestCopyIn`, check `onZeroSharedWeak` executability (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `std::runtime_error`), and roll back `weakOwners` while preserving `errno` on validation failure.
