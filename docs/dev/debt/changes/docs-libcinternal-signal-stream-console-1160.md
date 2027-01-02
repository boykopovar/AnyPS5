# libSceLibcInternal

## change [sigblock and sigsetmask]

- [sigblock and sigsetmask](../../../core/libs/prx/libSceLibcInternal/SignalMask.cpp) (libSceLibcInternal) take signed 32-bit masks, return the previous mask and fill the upper signal-set words with zero, following FreeBSD 11.4 [sigcompat.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/compat-43/sigcompat.c). In a PS5 payload process (firmware 11.60, one run) both returned the previous mask, `sigblock` set the `SIGUSR1` bit in the thread's mask and `sigsetmask` replaced it, as here. The upper words and a title process were not measured. Mask storage and signal delivery use libkernel's `sigprocmask` and retain its limitations.

## change [__vfprintf]

- [__vfprintf](../../../core/libs/prx/libSceLibcInternal/Format.cpp) (libSceLibcInternal, NID `yAZ5vOpmBus`) takes three arguments (`stream, format, args`) and reuses the public `vfprintf` (`vfprintf_nid_postfix`), acquiring stream locks; a null stream calls `GuestFault_nid_no_patch`, and a closed one returns -1 without setting `errno`. a PS5 payload process (firmware 11.60, one run) raised `SIGSEGV` for a null stream and left `errno` at 0 for a closed one, where it also returned -1. The same run took the three-argument call and returned 4 for `n=7` and a newline, as here; in FreeBSD 11.4 `__vfprintf` ([vfprintf.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/stdio/vfprintf.c)) is an unlocked helper without a null check and with a fourth argument, the locale. Locking and a title process were not measured.
