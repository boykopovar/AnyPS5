# libc

## add Functional

- [libc++ basic_ostream<char>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) - the complete and base destructors are unmeasured on console. Their virtual-base handling and the sentry and output methods follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/ostream). A nonzero write with no buffer, an inaccessible guest object, or a missing stream buffer virtual function throws an uncaught invalid_argument. Only arithmetic insertion overloads are exported.
