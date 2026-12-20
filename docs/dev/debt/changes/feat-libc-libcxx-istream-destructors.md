# libc

## add Functional

- [libc++ istream destructors](../../../core/libs/prx/libc/src/LibcxxIstreamDestructors.cpp) (libc) - The `basic_istream<char>` destructors, their virtual-base thunks and the `basic_iostream<char>` base destructor follow LLVM libc++ 17.0.6 (`<istream>`), whose empty bodies store no vtable pointers when compiled by Clang, not measured on a console.
