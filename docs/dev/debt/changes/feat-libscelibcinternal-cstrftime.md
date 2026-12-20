# libSceLibcInternal

## add Functional

- [_CStrftime](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - not checked against `libSceLibcInternal.sprx` or on a console. The fifth argument is the `GuestLocale::TimeInfo` names table. `%c`, `%x`, `%X` and `%r` take their patterns from `dateTimeFormat`, `dateFormat`, `timeFormat` and `timeFormatAmPm`, the `E` forms from the matching era fields, `%a`/`%A` from `abbreviatedDays`/`fullDays`, `%b`/`%h`/`%B` from `abbreviatedMonths`/`fullMonths`, and `%p` from `amPm`. Other conversions still go through libc `strftime`. Null `time` or names throws; a null `format` formats as the table's `%c` pattern. Closes when: compared with the console module.
