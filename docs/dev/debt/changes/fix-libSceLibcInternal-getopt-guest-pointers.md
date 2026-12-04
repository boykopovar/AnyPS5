# libSceLibcInternal

## add Functional

- [getopt, getopt_long and getopt_long_only guest pointer validation](../../../core/libs/prx/libSceLibcInternal/Getopt.cpp) (libSceLibcInternal) - Console fault behaviour on unmapped or unwritable guest memory is unmeasured; `getopt`, `getopt_long`, and `getopt_long_only` throw `std::invalid_argument` instead of faulting when guest `options`, `argv` slots, argument strings, `longopts` entries or names, `__progname`, or writable `index`, `option.flag`, and permuted `argv` targets are unreadable or unwritable, preserving `errno` and avoiding partial writes across `index` and `option.flag`.
