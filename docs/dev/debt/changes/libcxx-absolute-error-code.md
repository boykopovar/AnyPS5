# libc

## add Functional

- [std::__1::__fs::filesystem::__absolute](../../../core/libs/prx/libc/src/LibcxxFilesystemAbsolute.cpp) (libc) follows libc++ 18.1.8 [`__do_absolute` and `__current_path`](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/src/filesystem/operations.cpp#L65-L79); the console's libc++ version is unverified. A given `error_code` is cleared to 0 in the module's libc++ system category before the path is read. When the guest `getcwd` fails, the `error_code` receives its errno in the generic category and the result is an empty path. Without an `error_code` that failure still throws through `NotImplemented_nid_no_patch`, because no guest libc++ `filesystem_error` is modelled. An unwritable `error_code` faults before the result is written.
