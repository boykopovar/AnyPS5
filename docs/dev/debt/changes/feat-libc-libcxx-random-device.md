# libc

## add Functional

- [std::__1::random_device](../../../core/libs/prx/libc/src/Random.cpp) (libc) - implements the three libc++ ABI imports listed for a homebrew title (#5927). [LLVM libc++ on FreeBSD](https://github.com/llvm/llvm-project/blob/8c28b1a63e5c8e63a18457b5c112d72b96162011/libcxx/src/random.cpp#L59-L65) uses stateless construction and destruction with a 32-bit system-entropy draw, here `HostEntropy_nid_no_patch`: the constructor ignores its token, the destructor does nothing and the object holds no state. libc++ [takes that path for `__FreeBSD__`](https://github.com/llvm/llvm-project/blob/8c28b1a63e5c8e63a18457b5c112d72b96162011/libcxx/include/__config#L85-L87), which [Clang defines for PS5 targets](https://github.com/llvm/llvm-project/blob/8c28b1a63e5c8e63a18457b5c112d72b96162011/clang/lib/Basic/Targets/OSTargets.h#L591). No system module of PS5 firmware 13.60 exports the three names, so the console provider and its entropy source have not been measured.
