# libc

## add Unknown function info

- [dl_iterate_phdr](../../../core/libs/prx/libc/src/specifics/linux/DlIteratePhdr.cpp) (libc) - on macOS a non-null callback is forwarded to host `dl_iterate_phdr`, which returns 0 when no guest `__APS5DATA/__meta` image is loaded, and on Windows a non-null callback throws `std::runtime_error` because host `dl_iterate_phdr` is unavailable; the console's non-null behavior is unmeasured. A null `callback` calls `GuestFault_nid_no_patch`, as the console faults on the dereference. Labels: code, tested, linux, macos, windows
