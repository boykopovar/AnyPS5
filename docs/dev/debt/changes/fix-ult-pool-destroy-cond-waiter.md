# libSceUlt

## change [sceUltWaitingQueueResourcePoolDestroy]

- [sceUltWaitingQueueResourcePoolDestroy](../../../core/libs/prx/libSceUlt/Export.cpp) refuses with `ULT_ERROR_STATE` when a thread is currently waiting on a pool-backed mutex (including a condition variable bound to that mutex), semaphore or queue, matching the PS5 libSceUlt disassembly (0x473a in or55417wcDk) for mutex, semaphore and queue waits; whether a condition-variable wait blocks destruction in the same way has not been measured on PS5 hardware. Bound but idle objects do not block pool destruction. Waiting-queue pool guest work area node accounting is not implemented.
