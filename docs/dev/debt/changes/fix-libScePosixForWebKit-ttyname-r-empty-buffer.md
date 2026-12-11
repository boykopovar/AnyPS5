# libScePosixForWebKit

## add Functional

- [ttyname_r](../../../core/libs/prx/libScePosixForWebKit/Filesystem.cpp) (libScePosixForWebKit) - a zero-length buffer reports `ERANGE`, per POSIX.1-2008 and FreeBSD 11.4 `ttyname.c`; `EINVAL` is retained only for a null buffer as a host-safety fallback. The console result for a zero-length buffer is not firmware-measured and is reference-derived.
