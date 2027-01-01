# libc

## add Functional

- [std::__1::codecvt<char,char,__mbstate_t> conversion methods](../../../core/libs/prx/libc/src/CodecvtUtf.cpp) (libc) - the six exact method imports listed for a homebrew title (#5927) follow [LLVM libc++'s no-conversion specialization](https://github.com/llvm/llvm-project/blob/8c28b1a63e5c8e63a18457b5c112d72b96162011/libcxx/src/locale.cpp#L1194-L1241). `do_in`, `do_out` and `do_unshift` report `noconv` and leave caller buffers untouched; length and encoding use one byte per character, so `do_encoding` and `do_max_length` answer 1, the value the C++ standard gives `do_max_length` for this specialization ([locale.codecvt.virtuals](https://eel.is/c++draft/locale.codecvt.virtuals)). The guest facet object is not read. No system module of PS5 firmware 13.60 exports these names, so the console provider has not been measured.
