# libSceLibcInternal

## change [getopt_long required argument]

- [getopt_long required argument](../../../core/libs/prx/libSceLibcInternal/Getopt.cpp) (libSceLibcInternal) - long options, an option string starting with `:` and a title process are not measured. A required argument is taken only while `optind` is below the caller's `argc`, as a payload process on firmware 11.60 did in three cases (two runs) with the argument behind `argc` (a string, NULL, and NULL followed by a string): it returned `?` with `optind` 2, `optopt` `a` and `optarg` NULL.
