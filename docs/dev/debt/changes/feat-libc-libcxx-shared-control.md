# libc

## add Functional

- [libc++ shared pointer control block](../../../core/libs/prx/libc/src/LibcxxSharedControl.cpp) (libc) supplies the base deleter query, both base destructors and weak-count RTTI imported by RetroArch Azahar (PPSA99169, #5927). The deleter query and base destructors follow [LLVM libc++ 17](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/memory.cpp), and the RTTI encodes a private base under the Itanium ABI. The firmware provider and full title behavior are unmeasured.
