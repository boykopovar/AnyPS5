# libc

## add Functional

- [fscanf and vfscanf at the end of a file](../../../core/libs/prx/libc/src/Formatting.cpp) (libc) - still read data that was appended after the stream reached its end, because the host's scanner refills the buffer. `fgetc`, `getc_unlocked`, `fgets`, `fread` and the calls built on them report the end until `clearerr`, a seek or `ungetc`, as the refill function of the `libc.prx` that PPSA02681 ships does (SHA-256 `3dc355d891cb7769acdb093ef6edea9fa1136f78ae3041e31d0a80c20394b09b`, address 0x57b50, read from disassembly and not run on a console): it returns at once when the end-of-file flag is set. C11 7.21.7.1 and FreeBSD 11.4's `__srefill` agree.
