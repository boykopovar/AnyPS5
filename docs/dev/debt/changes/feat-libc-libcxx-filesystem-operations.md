# libc

## add Functional

- [std::__1::__fs::filesystem operations](../../../core/libs/prx/libc/src/LibcxxFilesystemOperations.cpp) (libc) - `__status`, `__file_size`, both `__current_path`, `__create_directory`, `__create_directories`, `__remove`, `__rename` and `__equivalent` follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp); the console's libc++ version is unverified. `__symlink_status`, `__copy`, `__copy_file`, `__remove_all`, `__last_write_time`, `__permissions` and the directory iterators are not exported. Creating a directory over a symbolic link that loops reports `ELOOP` from `sceKernelMkdir`, where libc++ on Linux reports `EEXIST`. Imported by RetroArch cores (PPSA99169, #5927).
