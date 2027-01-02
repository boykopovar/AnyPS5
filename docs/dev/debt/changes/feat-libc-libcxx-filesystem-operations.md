# libc

## add Functional

- [std::__1::__fs::filesystem operations](../../../core/libs/prx/libc/src/LibcxxFilesystemOperations.cpp) (libc) - `__status`, `__symlink_status`, `__file_size`, `__last_write_time` (reading), both `__current_path`, `__create_directory`, `__create_directories`, `__remove`, `__remove_all`, `__rename` and `__equivalent` follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp); the console's libc++ version is unverified. Setting `__last_write_time` is not exported. `__remove_all` walks by path, not with `openat`, so a directory swapped for a link, or a USB volume for another, meanwhile is followed; it removes a link itself, where FreeBSD's `openat` fails with `EMLINK`. It refuses `/app0` and any folder above it with `EROFS`; `__remove` does not. Creating a directory over a looping link reports `ELOOP`, where libc++ on Linux reports `EEXIST`. Imported by RetroArch cores (PPSA99169, #5927).
