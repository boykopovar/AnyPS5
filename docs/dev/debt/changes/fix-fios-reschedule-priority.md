# libSceFios2

## change [`sceFiosOpRescheduleWithPriority`]

- [`sceFiosOpRescheduleWithPriority`](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) stores the new priority, clamped to -128..127, on an unfinished operation but does not reorder it: the host scheduler has no priority queues. The console's completion order after a reschedule is unverified.
