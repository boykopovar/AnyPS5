# libc

## add Functional

- [___runetype, __getCurrentRuneLocale](../../../core/libs/prx/libc/src/RuneLocale.cpp) (libc) - follow [FreeBSD 11.4 `runetype.c`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/locale/runetype.c), not a console module. `___runetype` searches only the extended ranges of the current rune table, as the FreeBSD function does, so it returns 0 for the first 256 characters and, with the default "C" table, for every character. No locale set with `uselocale` is considered. Imported by the PUAE core of RetroArch (PPSA99169, #5927).
