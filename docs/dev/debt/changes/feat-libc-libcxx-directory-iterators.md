# libc

## add Functional

- [libc++ directory iterators](../../../core/libs/prx/libc/src/LibcxxDirectoryIterator.cpp) (libc) - `directory_iterator` and `recursive_directory_iterator` construction, increment, dereference and `depth`, imported by RetroArch cores (PPSA99169, #5927) and Porpoise (PPSA99764), follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/directory_iterator.cpp). The layout of `directory_entry` is that of the same version. `options`, `__pop` and `directory_entry::__do_refresh` are not exported. The firmware provider and full title behavior are unmeasured.
