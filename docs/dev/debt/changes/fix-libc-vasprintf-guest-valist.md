# libc

## add Functional

- [printf family argument lists](../../../core/libs/prx/libc/include/WindowsFormatting.hpp) (libc) - Windows `FormatWindows` copies the guest `VaList` and each argument word with `GuestCopyIn`; an unreadable list, register save area or overflow area is the input the console's `_Printf` faults on, and `FormatArguments` calls `GuestFault_nid_no_patch(__func__)` for it, reporting it as `FormatArguments` or `Fetch` with the header line. The fault is a `GuestFaultError`, which the wide `printf` handlers rethrow instead of turning into `-1`. Console behaviour on those bytes is unmeasured, and the change costs one checked copy per argument. The Linux and macOS branches of `vasprintf`, `vfprintf`, `vprintf`, `vsprintf` and `vsnprintf` still read a guest `std::va_list` through the pointer directly for the formats the host C library handles; that path is unchanged. Closes when: measured on a PS5
