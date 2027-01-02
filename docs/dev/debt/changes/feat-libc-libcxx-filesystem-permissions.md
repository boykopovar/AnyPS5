# libc

## add Functional

- [std::__1::__fs::filesystem permissions](../../../core/libs/prx/libc/src/LibcxxFilesystemPermissions.cpp) (libc) - `__permissions` follows [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp); the console's libc++ version is unverified and nothing was compared with a console. Changing a symbolic link itself (`perm_options::nofollow`) takes libc++'s `fchmodat(AT_SYMLINK_NOFOLLOW)` branch; a libc++ built without that flag reports `operation_not_supported` instead, and which one the console has is unverified. On Windows and Linux the link's mode lasts only as long as the process, as for `fchmodat` in `libkernel_sys`. As in libc++ without assertions, options that name none or several of `replace`, `add` and `remove` are not refused: `add` wins over `remove`, and none means `replace`. Imported by the melonDS DS core of RetroArch (PPSA99169, #5927).
