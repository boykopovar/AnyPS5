# libc

## add Functional

- [libc++ basic_streambuf<wchar_t> and basic_streambuf swap](../../../core/libs/prx/libc/src/LibcxxStreambufLifecycle.cpp) (libc) - constructor, destructor, default virtuals, `uflow`, `xsgetn`, `xsputn`, type info and both `swap` members follow LLVM libc++ 17.0.6 (`<streambuf>`) with the 16-bit guest `wchar_t`, not a console module. The exports of a title's libc++ are not measured. The wide `underflow`, `pbackfail`, `overflow`, `seekoff` and `seekpos` defaults are reachable through the vtable but not exported. An inaccessible object throws `std::invalid_argument`, where libc++ crashes; a transfer stops at the last character that could be moved, as in the narrow functions.
