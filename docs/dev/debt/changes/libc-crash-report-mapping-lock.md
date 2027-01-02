# libc

## add Functional

- [Windows read traps](../../../core/libs/prx/libc/src/GuestWriteWatch.cpp) (libc) - a fault in code that holds the lock of the read traps still hangs without a crash report: their fault handler waits for the lock that the faulting thread holds itself. The lock of the [mapping tables](../../../core/libs/prx/libc/include/WindowsMappings.hpp) knows its owner and leaves such a fault to the crash report.
