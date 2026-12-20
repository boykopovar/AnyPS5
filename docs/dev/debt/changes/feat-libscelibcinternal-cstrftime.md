# libSceLibcInternal

## add Functional

- [_CStrftime](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - not checked against `libSceLibcInternal.sprx` or on a console. The fifth argument is the `GuestLocale::TimeInfo` names table. `%c`, `%x`, `%X` and `%r` take their patterns from that table, the `E` forms take theirs from its era formats, and `%a`, `%A`, `%b`, `%B`, `%h` and `%p` take day, month and AM/PM names from the same table. Other conversions still go through libc `strftime`. Null `time` or names throws; a null `format` formats as the table's `%c` pattern. Closes when: compared with the console module.
