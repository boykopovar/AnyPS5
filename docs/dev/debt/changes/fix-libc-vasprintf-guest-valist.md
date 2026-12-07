# libc

## add Functional

- [printf family argument lists](../../../core/libs/prx/libc/include/WindowsFormatting.hpp) (libc) - Windows `FormatWindows` copies the guest `VaList` and each argument word with `GuestCopyIn`, so an unreadable list, register save area or overflow area throws `std::invalid_argument` where the console's `_Printf` reads the same bytes and faults; console fault handling is unmeasured, and the change costs one checked copy per argument. The Linux and macOS branches of `vasprintf`, `vfprintf`, `vprintf`, `vsprintf` and `vsnprintf` still read a guest `std::va_list` through the pointer directly for the formats that the host C library handles; that path is unchanged. Closes when: measured on a PS5
