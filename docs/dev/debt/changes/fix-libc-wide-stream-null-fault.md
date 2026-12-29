# libc

## change [ungetwc, fgetwc, fputwc, fputws and fgetws]

- [ungetwc, fgetwc, fputwc, fputws and fgetws](../../../core/libs/prx/libc/src/StandardStreams.cpp) (libc) - a null stream calls `GuestFault_nid_no_patch` before any other argument is used, except that `fgetws` still returns null for a size below 2 first; that order is not measured. In the `libc.prx` shipped by titles (measured on PPSA07923), the console does not validate the stream pointer and faults with an access violation on `ungetwc`, `fgetwc`, `fputwc`, `fputws` and `fgetws` when passed a null stream.
