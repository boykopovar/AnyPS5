# libc

## add Functional

- [Classic libc++ codecvt<char32_t, char>](../../../core/libs/prx/libc/src/LibcxxClassicFacets.cpp) (libc) has no constructor, destructor or RTTI exports, so its type record is internal. It follows the [LLVM libc++ 18.1.8 UTF-8 conversions](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/src/locale.cpp): strict UTF-8 up to U+10FFFF without surrogates, `partial` for a truncated sequence or a full output, `error` for invalid bytes, `length` stopping at the first incomplete or invalid sequence, encoding 0 and maximum length 4. Retail firmware is unmeasured. Unreadable input and unwritable output or next pointers fault after the earlier output is written, and deleting the static facet throws.
