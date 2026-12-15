# libc

## add Unknown function info

- [sceLibcMspaceCalloc, sceLibcMspaceRealloc, sceLibcMspaceReallocalign](../../../core/libs/prx/libc/src/Mspace.cpp) (libc) - the arena is guest-provided memory, so the zero fill and the moved block go through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` in 4096-byte steps; an unreadable source or unwritable destination raises `GuestFault_nid_no_patch`, and the failed allocation is released before the fault in all three paths. Writes the caller performs on a returned block are still direct, as the console contract expects. The console's behaviour on unmapped arena memory is unmeasured.
