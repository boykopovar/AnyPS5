# libc

## add Functional

- [libc++ num_put<char>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) - libc's `num_put<char, ostreambuf_iterator<char>>` facet follows [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/locale) `<locale>` and `locale.cpp`, not a console module. Its vtable has no typeinfo and its `do_put` members, vtable and constructor are not exported: a guest cannot derive from it. libc's `snprintf` formats the numbers (`%p` without `0x`, `L` for `long double`). For a locale equal to the classic one, which holds no `ctype<char>` or `numpunct<char>` objects, the classic values are used: `.`, `,`, no grouping, `true`, `false` and widening as is. Other locales need guest `ctype<char>` and `numpunct<char>` facets, or `use_facet` throws `NotImplemented_nid_no_patch`. A long string from a guest `numpunct` is freed with `operator delete(void*)` (no sized deallocation). Deleting the facet throws `invalid_argument`.
