# libkernel

## add Functional

- [Equeue exit-in-wait cleanup](../../../core/libs/prx/libkernel/Equeue/Equeue.cpp) (libkernel) - Untested on macOS, and on Linux/macOS `KernelEqueuePrivate::RemoveDescriptorEvents` leaves a window between releasing `TimedWait::DeliveryDeferral` and `TimedWait::Condition::Wait` unlocking or reacquiring `m_mutex` where a raised exception can still run with `m_mutex` held (part of #31814). `MeasureFiles` and `WaitForDescriptors` clean up `m_measuring`, `m_pollers`, watched-queue pollers, and `WaitSet` references on handler exit, and `m_measured` uses `TimedWait::Condition` so an exiting close waiter leaves no `pthread_cond_t` waiter behind.
