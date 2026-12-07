# libc

## add Functional

- [libc++ narrow basic_istringstream vtable and VTT](../../../core/libs/prx/libc/src/LibcxxIstringstreamVtable.cpp) (libc) - Follows the LLVM libc++ and PS5 Payload SDK v0.42 10-slot Itanium vtable (`+0x78` / `-0x78` virtual `basic_ios<char>` offsets) and 4-entry VTT for `std::__1::basic_istringstream<char>`. The retail firmware provider, full title execution, and unification of the internal `basic_istream<char>` RTTI and construction vtable entries with open PRs #28742 and #28798 remain unverified.
