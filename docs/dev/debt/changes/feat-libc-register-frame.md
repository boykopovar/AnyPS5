# libc

## add Functional

- [__register_frame, __deregister_frame](../../../core/libs/prx/libc/src/exception/Unwind.cpp) (libc) - follow [LLVM libunwind 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libunwind/src/libunwind.cpp), not a console module: the argument is one FDE, not a whole `.eh_frame` section as in libgcc, and an entry that does not decode, such as a CIE or an FDE with a bad augmentation, is ignored. The unwinder looks at a registered frame only when no loaded module describes the address. An FDE or CIE record that is not readable over its whole length raises a guest fault. An exception thrown through generated code is tested on Linux; Windows and macOS test the lookup and one unwind step. Imported by the Flycast core of RetroArch (PPSA99169, #5927).
