# libc

## change [Reads on a write-only stream]

- [Reads on a write-only stream](../../../core/libs/prx/libc/include/FileStream.hpp) (libc) - only `getc`, `getc_unlocked`, `putc` and `putc_unlocked` were measured on a PS5 (payload process, firmware 11.60, probe `libc_unlocked_errno`, build `42244fd5f956`), and macOS was not run. A read on a write-only stream and a write on a read-only one fail with the error indicator and leave `errno` untouched, as the titles' own `libc.prx` (SDK 2.00 to 9.00), relinked and run on the same streams, does for `fgetc`, `fgets`, `fread`, `fscanf`, `fgetwc`, `fgetws`, `fwscanf`, `fputc`, `fputs`, `fwrite`, `fprintf`, `fputwc`, `fputws` and `fwprintf`, and for `puts`, `putchar`, `printf` and `wprintf` on a read-only `stdout`. `ungetc` and `ungetwc` return `EOF` without either, as FreeBSD 11.4's [`__srefill`](https://github.com/freebsd/freebsd-src/blob/d106002967eff712894ab8b5337bbbff106ce5e0/lib/libc/stdio/refill.c#L84-L88) and `__ungetc` do
