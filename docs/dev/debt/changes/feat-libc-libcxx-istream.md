# libc

## add Functional

- [libc++ istream input](../../../core/libs/prx/libc/src/LibcxxIstream.cpp) (libc) - `get`, `peek`, `read`, `unget`, `ignore` and `putback` of `std::__1::istream` follow LLVM libc++ 17.0.6 (`<istream>`, `<ostream>`), not measured on a console. A state bit that the guest enabled through `exceptions()` throws `NotImplemented_nid_no_patch` after the bit is stored, since `std::__1::ios_base::failure` is not exported; an exception thrown by the guest's own stream buffer is rethrown as it is.
