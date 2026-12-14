# libSceLibcInternal

## change [Additional imported names](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - `_Fgpos`

- [Additional imported names](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - `_Fofind`, `_Fofree`, `_Fopen`, `_Foprep`, `_Frprep`; `_Frprep` now switches a readable stream to read mode through the port's `FileStream` and answers 0, answers -1 for a closed one, and calls `GuestFault_nid_no_patch` for a null stream as `_Fgpos` does, with the console answer unmeasured; the other names still throw

## add Functional

- [_Fgpos and _Fspos](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) are not measured on a console. They follow the `libc.prx` that titles ship (SDK 2.00 to 9.00, same logic; SDK 4.00 at `0x55c80` and `0x59940`), whose `ftell` and `fgetpos` call `_Fgpos` and `fseek` and `fsetpos` call `_Fspos`. Only the 8-byte offset of the console's 24-byte `fpos_t` is used, not its conversion state, so `_Fgpos` with a position throws while a low surrogate is pending. The position and the seek go through libc's `ftello` and `fseeko`, so their gaps apply, except that a `SEEK_SET` target of -1 returns -1 with `errno` untouched, as the console does. A `SEEK_CUR` target of 0 on a stream `fseeko` refuses (a pipe) returns -1, where the console skips the seek and returns 0. A null stream, an unwritable `fpos_t` given to `_Fgpos` and an unreadable one given to `_Fspos` after its flush and `way` check call `GuestFault_nid_no_patch`, where the console module faults.
