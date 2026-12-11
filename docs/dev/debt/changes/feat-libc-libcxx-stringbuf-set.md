# libc

## add Functional

- [libc++ string buffer setter](../../../core/libs/prx/libc/src/LibcxxStringbufSet.cpp) (libc) - `basic_stringbuf<char>::str(const string&)` follows LLVM libc++ 17.0.6 (`<sstream>`, `<string>`), including the capacity a replaced string grows to, not measured on a console.
