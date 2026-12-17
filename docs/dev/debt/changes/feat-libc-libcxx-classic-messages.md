# libc

## add Functional

- [Classic libc++ messages<char>](../../../core/libs/prx/libc/src/LibcxxClassicFacets.cpp) (libc) is a static facet with an internal type record naming `locale::facet` and `messages_base`, as [LLVM libc++ 18.1.8 `<locale>`](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/include/locale) declares it, so `use_facet` returns it. `do_open`, `do_get` and `do_close` call `NotImplemented_nid_no_patch`: libc++ opens catalogs with `catopen` only where `_LIBCPP_HAS_CATOPEN` is set, libc exports no `catopen`, and the console's libc++ build configuration is not public, so whether a catalog opens and what `do_get` returns are unknown. Deleting the static facet throws.
