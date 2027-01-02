# libSceUserService

## change [sceUserServiceGetEvent](../../../core/libs/prx/libSceUserService/Export.cpp) - the console's result and queue behavior for a non-null unwritable output are unmeasured.

- [sceUserServiceGetEvent](../../../core/libs/prx/libSceUserService/Export.cpp) (libSceUserService) - the console's result and queue behavior for a non-null unwritable output are unmeasured; AnyPS5 builds the event locally and copies it with `GuestCopyOut_nid_no_patch`, and a failed copy calls `GuestFault_nid_no_patch` (the output write is unchecked in the other firmware 13.60 getters that were read) while retaining the queued event. Initialization, null-output and empty-queue checks precede the copy.
