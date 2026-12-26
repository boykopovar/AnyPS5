# libc

## add Functional

- [Classic libc++ numpunct<char>, numpunct<wchar_t> and collate<char>](../../../core/libs/prx/libc/src/LibcxxClassicFacets.cpp) (libc) have no constructor, destructor or RTTI exports, so their type records are internal. They follow the [LLVM libc++ 18.1.8 classic facets](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/include/__locale): `.`, `,`, an empty grouping, `true` and `false` in the guest's 16-bit `wchar_t` for the wide facet, and `collate`'s signed byte order, copy and hash. Retail firmware is unmeasured. Unreadable ranges and unwritable results fault, reversed or half-null ranges throw `invalid_argument`, and deleting a static facet throws.
