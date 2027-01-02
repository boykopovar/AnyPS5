# libc

## add Functional

- [Classic libc++ messages<char>](../../../core/libs/prx/libc/src/LibcxxClassicFacets.cpp) (libc) - follows the build of [LLVM libc++ `messages`](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/locale) without `catopen`: `do_open` finds no catalog and returns -1, `do_get` returns the default message and `do_close` does nothing. A module built with `catopen` would open catalogs through `NLSPATH` and cut a default message at its first null byte. `boost::cpp_regex_traits<char>`, which the Azahar core of a public homebrew contains, takes this facet in its constructor and opens a catalog only when the program names one. The console provider and the core were not run.
