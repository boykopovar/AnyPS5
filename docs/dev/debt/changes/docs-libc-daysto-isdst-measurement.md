# libSceLibcInternal

## change [`_Daysto`, `_FXp_getw` and `_Isdst`]

- [`_Daysto`, `_FXp_getw` and `_Isdst`](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - the table beyond month 11 and `_FXp_getw` are not measured. Within months 0 to 11 they follow firmware 13.42's libSceLibcInternal (disassembly): `_Isdst` returns -1 without reading its argument, `_Daysto(year, month)` adds the leap days before `year` to a twelve-entry common or leap month table as Dinkumware's does, and `_FXp_getw` follows `_Xp_getw` for `float` parts. That module indexes the table with any month, and a month outside 0 to 11 throws here instead of reading past it. A payload process on firmware 11.60 (two runs) agreed for `_Daysto` with years 0 to 4, 70, 100, 104 and 200 and months 0 to 11 of 103 and 104, and for `_Isdst` of NULL and a zeroed `tm`. It returned 25 without a signal for `_Daysto(104, 12)` and `_Daysto(104, -1)`, the value for month 0; other indices are not measured.
