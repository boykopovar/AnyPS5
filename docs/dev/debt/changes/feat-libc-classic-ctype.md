# libc

## add Functional

- [Classic libc++ ctype<char>](../../../core/libs/prx/libc/src/RuneLocale.cpp) (libc) has no direct constructor, destructor or RTTI exports. The locale's facet object uses the 64-bit rune mask table and object layout from [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) and follows the [LLVM libc++ 18.1.8 ctype contract](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/src/locale.cpp). Retail firmware is unmeasured. Ranges that cannot be read or written through guest memory throw, and direct deletion of the static classic object throws.
