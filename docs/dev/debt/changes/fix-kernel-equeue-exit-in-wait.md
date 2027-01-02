# libkernel

## add Functional

- [Equeue exit-in-wait cleanup](../../../core/libs/prx/libkernel/Equeue/Equeue.cpp) (libkernel) - Untested on macOS; on Linux/macOS `KqueueDescriptorClosed`'s `ThreadExitCleanup` frees its queue snapshot (and runs `~KernelEqueuePrivate()` if it held the last reference) inside POSIX signal context, matching `scePthreadExit`'s pre-existing `UnregisterStack` path (part of #31814). `MeasureFiles` and `WaitForDescriptors` clean up `m_measuring`, `m_pollers`, watched-queue pollers, and `WaitSet` references on handler exit, and `m_measured` uses `TimedWait::Condition`.
