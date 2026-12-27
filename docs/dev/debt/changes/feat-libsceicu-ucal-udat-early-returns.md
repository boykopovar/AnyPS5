# libSceIcu

## add Functional

- [ICU date format symbol count and calendar exports](../../../core/libs/prx/libSceIcu/DateFormat.cpp) follow ICU 68.2 [udat.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/udat.cpp): `udat_countSymbols` (748-880) returns 0 for a null format, which neither of its `dynamic_cast`s matches; `udat_getCalendar` (447-451) has no early return, so it has its prototype and throws for every input. Every path that needs `UDateFormat` objects and date format data throws `NotImplemented_nid_no_patch`. Unverified on a console. Closes when: those are implemented and compared with the console.
