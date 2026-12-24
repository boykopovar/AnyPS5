# libc

## change [__atomic_load, __atomic_store, __atomic_exchange and __atomic_compare_exchange]

- [__atomic_load, __atomic_store, __atomic_exchange and __atomic_compare_exchange](../../../core/libs/prx/libc/src/AtomicBuiltins.cpp) (libc) - the generic, size-parameterised libatomic entry points are a single `ud2` in the `libc.prx` bundled with PPSA08427 (disassembly), so the console traps on any call; they call `GuestFault_nid_no_patch`.
