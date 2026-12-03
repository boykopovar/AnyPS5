# libc

## add Unknown function info

- [__cxa_vec_* guest pointer and callback validation](../../../core/libs/prx/libc/src/exception/ArraySupport.cpp) (libc) - console fault behavior for invalid guest array buffers, cookies, or non-executable callbacks is unverified; `__cxa_vec_ctor`/`cctor`/`dtor`/`cleanup`/`new*`/`delete*` validate array ranges and cookies via `GuestArena::HostWrite` / `GuestReadable` / `GuestWritable` / `GuestCopyIn` / `GuestCopyOut` and verify non-null callbacks via executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `NotImplemented_nid_no_patch`), throwing `std::invalid_argument` while preserving `errno`.
