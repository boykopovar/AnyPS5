# libSceAgcDriver

## add Functional

- [Frame capture allocation inventory](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - `GuestAllocationsAcquireAll` leaves out ranges that a running unmap or protection mutation has already checked, because they stay retiring until that mutation ends, and FrameRecorder cannot tell such an inventory from a complete one. If the mutation then fails, a capture taken in that window omits a range that stays mapped.
