# libc

## add Unknown function info

- [fgetws buffer](../../../core/libs/prx/libc/src/FormattingWide.cpp) (libc) - the line is read into a host string and written with its terminator in one `GuestCopyOut_nid_no_patch` after the reading stops. The console stores each unit as it reads it, so where a null or unwritable buffer calls `GuestFault_nid_no_patch` here (with `errno` kept), the console has consumed only the first unit it could not store, and a buffer that becomes unwritable partway is written up to that point there and not at all here.
