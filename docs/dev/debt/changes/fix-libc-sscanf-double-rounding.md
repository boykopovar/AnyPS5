# libc

## add Functional

- [fscanf and vfscanf](../../../core/libs/prx/libc/src/Formatting.cpp) (libc) on Windows read `%la`, `%le`, `%lf` and `%lg` through the host `vfscanf`, which rounds to long double and then to double, so an input close to halfway between two doubles can be stored one unit away from what `strtod` returns. `sscanf`, `vsscanf` and their `_s` forms use `strtod`
