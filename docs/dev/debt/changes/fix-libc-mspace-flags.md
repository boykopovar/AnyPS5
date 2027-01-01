# libc

## add Functional

- [sceLibcMspaceCreate flags](../../../core/libs/prx/libc/src/Mspace.cpp) - the console accepts flag bits 0 and 4 and returns null with `EINVAL` for any other bit; the `libc.prx` of PPSA09141 tests `flags & ~5`. Bit 4 only makes that libc print the arena chunk statistics when an allocation fails, so this arena accepts it and does not dump. Closes when: a title needs the failure dump on a console run.