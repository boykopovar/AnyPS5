# libc

## add Unknown function info

- [fopen, freopen and fdopen mode string](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the console's limit on the mode string and its result for one it cannot read are not measured. `ParseFileMode` read the caller's `mode` in place, so a mode on an unreadable page or one without a terminator that runs into a protected page crashed the host. The three exports now copy the mode with `CopyGuestString_nid_no_patch`, capped at 64 bytes, and answer null with `errno` 14 for an unreadable mode. A mode without a terminator in its first 64 bytes gives `ENAMETOOLONG` (63). A mode whose first character is not `r`, `w` or `a`, or that combines `x` with `r` and no `+`, still gives `EINVAL` (22); a suffix past the first character outside `b+xev` is ignored, as before. A null mode keeps each export's answer: `EINVAL` for `fdopen` and `freopen`, and the existing throw for `fopen`; only `fopen_s` and `freopen_s` use the constraint handler.
