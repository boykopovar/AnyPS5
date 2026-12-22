# libc

## add Unknown function info

- [fopen and freopen](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the console's result for a null file name, its limit on the file name length and the `freopen` difference are not measured. `fopen` returns null for a null file name without touching `errno`; `freopen` returns null with `errno` 45 when the stream is open and 9 when it is closed. Both return null with `errno` 14 for a name on an unreadable page or an unterminated name that runs into one, instead of throwing or crashing the host: `freopen` copies the name before it compares it with the random-device paths, as `fopen` does, and retires the stream on a failed copy as it already did on a name it could not resolve, so an over-long name still answers 63 and leaves no open stream. On a console `freopen` with a null name left a stream that aborted in `fclose`, which this code does not reproduce; the null `mode` pointer is read in place.
