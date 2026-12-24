# libc

## add Functional

- [Classic libc++ codecvt<char32_t,char,__mbstate_t>](../../../core/libs/prx/libc/src/CodecvtUtf.cpp) (libc) - console behavior is unmeasured; missing facet/RTTI exports bar guest subclassing. Valid calls follow [LLVM libc++ 18.1.8 locale.cpp](https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/src/locale.cpp#L2889-L2952) (`ucs4_to_utf8` 1973-2021, `utf8_to_ucs4` 2023-2124, `utf8_to_ucs4_length` 2126-2205) and [`__locale`](https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/include/__locale): stateless UTF-8/UTF-32 (surrogates/`>U+10FFFF` error), `frm_nxt` then `to_nxt` post-conversion, `do_unshift` `noconv`, `do_encoding` 0, `do_always_noconv` false, `do_max_length` 4. Reversed or mismatched ranges, failed checked guest access and static-facet deletion throw `std::invalid_argument`.
