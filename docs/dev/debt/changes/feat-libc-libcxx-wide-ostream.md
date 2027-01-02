# libc

## add Functional

- [libc++ basic_ostream<wchar_t> and num_put<wchar_t>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) - `sentry`, `put`, the integer, `bool` and pointer inserters, `num_put<wchar_t>::id` and the classic facet follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/ostream), not a console module, and share the narrow code, so its gaps apply. `wchar_t` is the 16-bit guest type. The `float`, `double`, `long double`, manipulator and stream buffer inserters and `flush` of the wide stream are not exported. Imported by the MAME core of RetroArch (PPSA99169, #5927).
