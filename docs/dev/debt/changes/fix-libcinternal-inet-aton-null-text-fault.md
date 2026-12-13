# libSceLibcInternal

## change [inet_aton, inet_addr, inet_ntoa and inet_ntoa_r]

- [inet_aton, inet_addr, inet_ntoa and inet_ntoa_r](../../../core/libs/prx/libSceLibcInternal/Inet.cpp) (libSceLibcInternal) follow the FreeBSD code in the console's `libSceLibcInternal.sprx` (SDK 4.5x build of `J03950001`, 0x8ADE0 to 0x8B3D0) and matched it on a PS5 (firmware 13.60) for 20 `inet_aton` inputs. `inet_ntoa_r` formats through libkernel's `__inet_ntop`, so a null buffer with room for the text throws and a null buffer that is too small sets `ENOSPC`, as `__inet_ntop` does for a null destination; the console's `inet_ntoa_r` was not measured with a null buffer. In a payload process on a PS5 (firmware 11.60) it returned the buffer with `127.0.0.1` for capacities 16 and 15, and for capacity 8 returned the buffer unwritten with `errno` 28, as here; a title process is not measured
