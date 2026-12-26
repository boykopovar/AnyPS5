# libc

## add Functional

- [libc++ istream positions, getline and wide stream transfers](../../../core/libs/prx/libc/src/LibcxxIstream.cpp) (libc) - `tellg` and both `seekg` for `char` and `wchar_t`, `istream::getline(char*, streamsize, char)`, `wistream::read`, `wostream::write` and `ostream::operator<<(const void*)` follow LLVM libc++ 17.0.6 (`istream`, `ostream`). RetroArch cores (PPSA99169, #5927) import all ten; Porpoise (PPSA99764) imports all but the last. A failure with `exceptions()` enabled throws `std::runtime_error` instead of `ios_base::failure`, as in the other istream functions. The firmware provider and full title behavior are unmeasured.
