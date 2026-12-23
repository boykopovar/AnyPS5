# libc

## add Unknown function info

- [fopen and freopen](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the console's results for a null file name apart from `freopen` on a closed stream (measured `EBADF`, 9), and its limit on the file name length, are not measured. With a valid mode, `freopen` now copies the name before it compares it with the random-device paths, as `fopen` does, and retires the stream on a failed copy; a name whose copy reaches an unreadable page before the 1024-byte copy limit gives null with `errno` 14, while a name without a terminator in that limit gives 63. `fopen` returns null for a null name without touching `errno`; `freopen` returns 45 for an open stream and 9 for a closed one. On a console `freopen` with a null name left a stream that aborted in `fclose`, which this code does not reproduce. A null `mode` makes `fopen` throw and `freopen` answer 22; a non-null unreadable `mode` is still read in place.
