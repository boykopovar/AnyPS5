# libSceJemspace

## add Functional

- [sceJemspacePosixMemalign](../../../core/libs/prx/libSceJemspace/Export.cpp) copies the allocated pointer to the guest `allocation` result with `GuestCopyOut_nid_no_patch` and calls `GuestFault_nid_no_patch` when that result is not writable, including a null one; the allocation is released before the fault. That copy has a third outcome: on the Linux `process_vm_writev` fallback a failure other than `EFAULT` throws `std::runtime_error`, and the allocation is released as the throw unwinds. The console's answer for an unwritable result and for that failure is not measured, so both are host safety fallbacks. The invalid-alignment (22) and allocation-failure (12) returns are unchanged.
