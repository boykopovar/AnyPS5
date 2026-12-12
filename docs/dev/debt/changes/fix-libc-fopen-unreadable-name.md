# libc

## add Unknown function info

- [fopen](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - whether `errno` is preserved for a null file name, the console's limit on the file name length and the `freopen` difference are not measured or not reproduced. `fopen` returns null for a null file name without touching `errno`, and null with `errno` 14 for a name on an unreadable page or an unterminated name that runs into one, instead of throwing or crashing the host. On a console `freopen` with a null name left a stream that aborted in `fclose`, which this code does not reproduce; the null mode pointer and `freopen` are unchanged.
