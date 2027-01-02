# libc

## add Functional

- [libc++ narrow ifstream](../../../core/libs/prx/libc/src/LibcxxIfstream.cpp) (libc) - The `basic_ifstream<char>` vtable, VTT, type record and both `open` overloads, and the `basic_ofstream<char>` type record, follow LLVM libc++ 17.0.6 (`<fstream>`) and the Itanium C++ ABI object layout: file buffer at `+0x10`, `basic_ios<char>` at `+0x1a8`. Opening, reading and stream exceptions inherit the filebuf and `ios_base` gaps. Not measured on a console.
