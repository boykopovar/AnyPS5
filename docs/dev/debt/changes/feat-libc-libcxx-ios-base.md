# libc

## add Functional

- [libc++ ios_base](../../../core/libs/prx/libc/src/LibcxxIosInit.cpp) (libc) - `ios_base::init`, `getloc`, `imbue` and the `basic_ios<char>` base destructor follow LLVM libc++ 17.0.6 (`<ios>`, `ios.cpp`), not measured on a console. The destructor leaves the object's vtable pointer as it is, since the `basic_ios` and `ios_base` vtables are not exported, so an erase callback sees the stream's own type. `register_callback`, `iword`, `pword` and `copyfmt` are not exported.
