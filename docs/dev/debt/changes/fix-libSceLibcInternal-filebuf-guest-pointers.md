# libSceLibcInternal

## add Unknown function info

- [basic_filebuf guest pointer validation](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal) - console fault behavior for invalid guest `basic_filebuf` pointers or non-executable `overflow` vtable entries is unverified; `FilebufStream` and `basic_filebuf<wchar_t>::sync` read `file`, `vtable`, and `vtable->overflow` via overflow-checked `GuestArenaPrepareHostRead` / `GuestReadable` / `GuestCopyIn` and verify `overflow` via platform executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `NotImplemented_nid_no_patch`), calling `GuestFault_nid_no_patch` while preserving `errno`, because the console reads these fields directly and faults on an unreadable object or vtable or a non-executable `overflow`.
