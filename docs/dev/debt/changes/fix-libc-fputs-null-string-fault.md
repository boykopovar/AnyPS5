# libc

## change [_ZSt14_Atomic_assertPKcS0_]

- [_ZSt14_Atomic_assertPKcS0_](../../../core/libs/prx/libc/src/StdioExtras.cpp) (libc, NID `u2tMGOLaqnE`) - writes the assertion message to the guest `_Stderr` stream and aborts. On a console (disassembly of SDK 7.00 `libc.prx` at 0x80170), a null expression faults when passed to `fputs`.
