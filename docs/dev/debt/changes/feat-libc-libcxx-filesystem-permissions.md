# libc

## add Functional

- [std::__1::__fs::filesystem permissions](../../../core/libs/prx/libc/src/LibcxxFilesystemPermissions.cpp) (libc) - `__permissions` follows [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp); the console's libc++ version is unverified and nothing was compared with a console. Changing a symbolic link itself (`perm_options::nofollow`) throws through `NotImplemented_nid_no_patch`: `lchmod` and `fchmodat` are in `libkernel_sys`, which `libc` does not call. As in libc++ without assertions, options that name none or several of `replace`, `add` and `remove` are not refused: `add` wins over `remove`, and none means `replace`. Imported by the melonDS DS core of RetroArch (PPSA99169, #5927).
