# libc

## add Functional

- [libc++ wide stream destructors and type info](../../../core/libs/prx/libc/src/LibcxxWideStreams.cpp) (libc) - `basic_istream<wchar_t>`, `basic_ostream<wchar_t>` and `basic_ios<wchar_t>` destructors, the virtual-base thunks and the two stream type infos follow LLVM libc++ 17.0.6 and the Itanium C++ ABI, not a console module. The exports of a title's libc++ are not measured. The base destructors leave the object unchanged, so its table pointers stay those of the derived class until the virtual base is destroyed. The `basic_ios<wchar_t>` type info is only reachable through the streams and is not exported. The wide stream vtables and construction tables are not exported either.
