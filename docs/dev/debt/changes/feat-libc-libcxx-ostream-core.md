# libc

## add Functional

- [libc++ basic_ostream<char>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) has unverified console behavior and lacks the `operator<<` exports. The stream operations, `ios_base::clear` and sentry follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/ostream). The base destructor ignores its VTT and performs no work, matching clang's output. The complete destructor follows the vtable's virtual-base offset to destroy `basic_ios<char>`. Without a stream buffer, `put` sets `badbit`, and `flush` and sentry destruction do nothing. A nonzero `write` on a good stream without a buffer throws `invalid_argument`, where libc++ crashes. Null or unreadable stream and vtable pointers, and missing stream-buffer virtual functions, also throw `invalid_argument`, which propagates instead of setting `badbit`.
