# libc

## add Functional

- [libc++ narrow basic_ostringstream vtable and VTT](../../../core/libs/prx/libc/src/LibcxxOstringstreamVtable.cpp) (libc) - Follows the LLVM libc++ and PS5 Payload SDK v0.42 10-slot Itanium vtable (`+0x70` / `-0x70` virtual `basic_ios<char>` offsets) and 4-entry VTT for `std::__1::basic_ostringstream<char>`. The retail firmware provider, full title execution, and unification of the internal `basic_ostream<char>` RTTI and construction vtable entries with open PR #29111 remain unverified.
