# libSceLibcInternal

## add Functional

- [_CStrftime](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - not checked against `libSceLibcInternal.sprx` or on a console. `%c`, `%x`, `%X` and the same conversions after an `E` or `O` modifier use the C-locale patterns `%a %b %e %H:%M:%S %Y`, `%m/%d/%y` and `%H:%M:%S`, including when `ANYPS5_TIME_FORMAT=host`. Other conversions still go through libc `strftime`. Null `time` throws; a null `format` formats as C-locale `%c`. Closes when: compared with the console module.
