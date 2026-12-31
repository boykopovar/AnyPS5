# libc

## add Functional

- [std::__1::__fs::filesystem copy](../../../core/libs/prx/libc/src/LibcxxFilesystemCopy.cpp) (libc) - `__copy` and `__copy_file` follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp). The console version and behavior are unverified. Link operations throw without `libkernel_sys`. Its `symlink` throws for absolute targets and parent traversals that the host would resolve to a different guest path, even with an error-code argument. Windows may require symlink privileges and can misclassify dangling directory links as file links. As in libc++, a directory read error after the first entry ends traversal silently, close failures go unreported, and a target created between inspection and open is not truncated. Copying a directory recursively into itself is unchecked. Content read or write failures report `EIO` as in libc++'s stream path. Imported by RetroArch's Dolphin core (PPSA99169, #5927).
