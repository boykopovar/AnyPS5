# libc

## add Functional

- [Classic libc++ codecvt<char32_t,char,__mbstate_t>](../../../core/libs/prx/libc/src/CodecvtUtf.cpp) (libc) - console behavior is unmeasured, and no constructor, destructor, method or RTTI exports are added so guests cannot subclass it. Follows [LLVM libc++ 18.1.8 locale.cpp](https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/src/locale.cpp#L2889-L2952) (`ucs4_to_utf8` lines 1973-2021, `utf8_to_ucs4` 2023-2124, `utf8_to_ucs4_length` 2126-2205) and [`__locale`](https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/include/__locale): stateless UTF-8/UTF-32 rejecting surrogates and `>U+10FFFF`, `do_unshift` `noconv`, `do_encoding` 0, `do_always_noconv` false, `do_max_length` 4. Invalid guest pointers/ranges or deleting the static facet throw `std::invalid_argument`, where libc++ faults or is UB.
