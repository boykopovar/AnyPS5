# libc

## add Functional

- [std::__1 libc++ atomic waits on any location](../../../core/libs/prx/libc/src/AtomicWait.cpp) (libc) - `__libcpp_atomic_monitor`, `__libcpp_atomic_wait`, `__cxx_atomic_notify_one` and `__cxx_atomic_notify_all` for `const volatile void*`, imported by the Dolphin core of RetroArch (PPSA99169, #5927), follow [LLVM libc++ 17.0.6](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/atomic.cpp#L186-L217): a table of 256 entries turns every notification into a new 64-bit value, and both notifications wake all waiters of the entry. The table index is not libc++'s pointer hash, so the locations that share an entry differ. The firmware provider and full title behavior are unmeasured.
