# libc

## change [The scanf family](../../../core/libs/prx/libc/include/WindowsScanning.hpp)

- [The scanf family](../../../core/libs/prx/libc/include/WindowsScanning.hpp) (libc) - Linux stream formats with numbered arguments or host extensions can still return `EOF` after a suppressed conversion, as glibc does. Ordinary formats use the shared scanner for a suppressed conversion before the first assignment and return 0, as FreeBSD and the string scanners do. Windows stream conversions accept a `0x` prefix without a hexadecimal digit and consume its `x`; string scans use the shared prefix rejection rule. Windows host-backed floating conversions consume a dangling exponent marker (`1e`), where FreeBSD stops before it. On Linux `0x.` follows glibc: 2.44 rejects it, as PPSA02681's `libc.prx` does, 2.39 converts it to 0. `sscanf`, `vsscanf` and the `_s` forms scan `nan(...)` in process as that module does; the stream forms leave it to the host.
