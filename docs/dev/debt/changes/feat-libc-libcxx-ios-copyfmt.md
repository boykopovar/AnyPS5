# libc

## add Functional

- [libc++ ios_base::copyfmt and basic_ios<char>::copyfmt](../../../core/libs/prx/libc/src/LibcxxIosCopyfmt.cpp) (libc) - follow LLVM libc++ 17.0.6 (`ios.cpp`, `<ios>`), not a console module. The exports of a title's libc++ are not measured. An array of the target is grown only when it is too small, so its capacity never shrinks. An inaccessible stream or array throws `std::invalid_argument`, where libc++ crashes; the target is then unchanged, except that array elements it had room for may already be overwritten.
