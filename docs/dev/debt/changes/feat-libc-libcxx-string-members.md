# libc

## add Functional

- [libc++ string members and conversions](../../../core/libs/prx/libc/src/LibcxxStringStorage.cpp) (libc) - `operator=(char)`, the substring `assign` and `append`, `insert(size_type, size_type, char)`, `replace` and both `compare` overloads for null-terminated text, `at`, `to_string` for `long`, `unsigned long long` and `double`, and `stol` follow LLVM libc++ 17.0.6 on the 24-byte layout observed in the guest. RetroArch cores (PPSA99169, #5927) import them. `to_string(double)` prints the digits of this library's `snprintf`, and `stol` reads numbers like its `strtoll`. The firmware provider and full title behavior are unmeasured.
