# libSceLibcInternal

## change [`_Daysto`, `_FXp_getw` and `_Isdst`]

- [`_Daysto`, `_FXp_getw` and `_Isdst`](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - `_FXp_getw` is not measured. They follow firmware 13.42's libSceLibcInternal (disassembly): `_Isdst` returns -1 without reading its argument, `_Daysto(year, month)` adds the leap days before `year` to a twelve-entry common or leap month table, indexed with any month, as Dinkumware's does, and `_FXp_getw` follows `_Xp_getw` for `float` parts. A payload process on firmware 11.60 (two runs) agreed for years 0 to 4, 70, 100, 104 and 200, months 0 to 11 of 103 and 104, and `_Isdst` of NULL and a zeroed `tm`. It returned 25, the value for month 0, for `_Daysto(104, 12)` and `_Daysto(104, -1)`: the entries beside the leap table are 0, so both months add 0 days for every leap year here. Other months outside 0 to 11, and those two of a common year, are not measured and throw.
