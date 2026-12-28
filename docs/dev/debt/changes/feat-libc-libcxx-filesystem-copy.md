# libc

## add Functional

- [std::__1::__fs::filesystem copy](../../../core/libs/prx/libc/src/LibcxxFilesystemCopy.cpp) (libc) - `__copy` and `__copy_file` follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp); the console's libc++ version is unverified and nothing was compared with a console. Copying a symbolic link itself (`copy_symlinks`), `create_symlinks` and `create_hard_links` throw through `NotImplemented_nid_no_patch`: `symlink`, `link` and `readlink` are in `libkernel_sys`, which `libc` does not call. As in libc++, an error while reading a directory after its first entry ends the copy without being reported. A failed read or write of the contents reports `EIO`, the error of libc++'s stream path. Imported by the dolphin core of RetroArch (PPSA99169, #5927).
