# libc

## add Functional

- [libc++ istream input](../../../core/libs/prx/libc/src/LibcxxIstream.cpp) (libc) - `get`, `peek`, `read`, `unget`, `ignore` and `putback` of `std::__1::istream` follow LLVM libc++ 17.0.6 (`<istream>`, `<ostream>`), not measured on a console. A state bit that the guest enabled through `exceptions()` throws `std::__1::ios_base::failure` after the bit is stored, as libc++ [`ios_base::clear`](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/ios.cpp) does; an exception thrown by the guest's own stream buffer sets `badbit`, and is rethrown as it is when the guest enabled `badbit`.
