# libc

## add Functional

- [std::__1::__fs::filesystem::__absolute](../../../core/libs/prx/libc/src/LibcxxFilesystemAbsolute.cpp) (libc) - the console's libc++ version is unverified, and the `pathconf` call that libc++ 18.1.8 [`__current_path`](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/libcxx/src/filesystem/operations.cpp#L65-L79) makes before `getcwd` on FreeBSD is not made. When the `filesystem_error` record or its `system_error` message cannot be allocated, the shared exception runtime terminates, where libc++abi first tries its emergency pool for the record and libc++ throws `bad_alloc` for the message.
