# libc

## add Functional

- [libc++ wide string resize, reserve and assignment](../../../core/libs/prx/libc/src/LibcxxWideString.cpp) (libc) - `basic_string<wchar_t>` `resize`, `reserve`, copy assignment and `__grow_by_and_replace` follow LLVM libc++ 17.0.6 (`<string>`) with 16-bit guest characters, not measured on a console. New capacities are rounded to 8 characters as in that release, while `__grow_by` keeps the older SDK helper's 4. Unreadable or inconsistent strings throw `std::invalid_argument`; in libc++ they are undefined.
