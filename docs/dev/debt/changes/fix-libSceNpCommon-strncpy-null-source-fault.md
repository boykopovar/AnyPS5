# libSceNpCommon

## change [sceNpStrncpyToBuf]

- [sceNpStrncpyToBuf](../../../core/libs/prx/libSceNpCommon/Strings.cpp) (libSceNpCommon) - with a null source and a zero limit, returns `0x80558008` for a buffer size of 0, writes an empty string for a size of 1 and faults for a larger size, as firmware 13.42 does in `strncpy`, read from disassembly and not measured on a console.
