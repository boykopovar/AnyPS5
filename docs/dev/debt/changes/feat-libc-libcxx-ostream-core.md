# libc

## add Functional

- [libc++ basic_ostream<char>](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc) - `ios_base::clear`, the `sentry` constructor and destructor, `put`, `write`, `flush` and the complete and base destructors follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/include/ostream) `<ostream>`, `<ios>`, `<streambuf>` and `ios.cpp`, not a console module. The base destructor does nothing and ignores its VTT, as clang emits no vtable pointer stores for the empty destructor body; the complete destructor runs the `basic_ios<char>` base destructor on the virtual base found through the vtable's virtual-base offset. Both are unmeasured. A null or unreadable stream, stream buffer or vtable and a missing stream buffer virtual function throw `invalid_argument`, which `put`, `write`, `flush` and the sentry destructor let through instead of setting `badbit`, where libc++ crashes. The `operator<<` overloads are not exported.
