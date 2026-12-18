# libc

## add Functional

- [std::__1::__fs::filesystem::__absolute](../../../core/libs/prx/libc/src/LibcxxFilesystemAbsolute.cpp) (libc) - the console provider and libc++ version are unverified. The null-`error_code` success path follows [LLVM libc++ 17](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/filesystem/operations.cpp) `__do_absolute` and `path::operator/=`, including its string growth for the result capacity. Imported by Azahar in RetroArch (PPSA99169, #5927).
