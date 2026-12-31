# libkernel

## add Functional

- [Equeue exit-in-wait cleanup](../../../core/libs/prx/libkernel/Equeue/Equeue.cpp) (libkernel) - `KernelEqueuePrivate::MeasureFiles` and `KernelEqueuePrivate::WaitForDescriptors` register `TimedWait::ThreadExitCleanup` callbacks with `TimedWait::DeliveryDeferral` around mutex-held setup and teardown (and around nested queue locks in `GatherWatched` and `ReleaseWatched`), so a guest thread calling `scePthreadExit` from an exception handler removes its `m_measuring` entries and notifies `m_measured`, and releases its `m_pollers` entries, watched-queue pollers, and `WaitSet` references (part of #31814). Untested on Windows and macOS; `MeasureFiles` exit cleanup has no dedicated test hook.
