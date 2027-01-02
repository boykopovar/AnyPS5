# libc

## add Functional

- [libc++ basic_ostream<char>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) - `ios_base::clear`, the `sentry`, `put`, `write`, `flush`, stream buffer insertion and the destructors follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/ostream), not a console module. The base destructor does nothing and ignores its VTT, as clang emits no vtable stores for the empty body; the complete one finds the virtual base through the vtable. Both are unmeasured. With no stream buffer, a nonzero `write` on a good stream throws `invalid_argument`, where libc++ crashes. So do an unreadable stream, stream buffer or vtable and a missing stream buffer virtual function, without setting `badbit`. Inserting a stream buffer copies one character at a time; as in libc++, an exception that the mask wants only for `failbit` is swallowed and also sets `badbit`.
