# libc

## add Functional

- [libc++ system_category, error_code::message and system_error constructors](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc) - follow LLVM libc++ 17.0.6 [`system_error.cpp`](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/system_error.cpp) and share the categories, message texts and exception storage of `generic_category` and `__throw_system_error`. RetroArch cores (PPSA99169, #5927) import `system_category()`, `error_code::message()`, `system_error(error_code)` and the base-object `system_error(error_code, const string&)`. The firmware provider and full title behavior are unmeasured.
