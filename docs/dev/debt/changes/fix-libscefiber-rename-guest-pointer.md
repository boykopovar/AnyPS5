# libSceFiber

## add Functional

- [sceFiberRename, sceFiberGetInfo](../../../core/libs/prx/libSceFiber/Export.cpp) (libSceFiber) - writing a fiber name through `GuestCopyOut_nid_no_patch`, and reading the whole 0x100-byte fiber object through `GuestCopyIn_nid_no_patch` before `sceFiberGetInfo` uses its fields, so a read-only object passed to rename or a fiber object that is not fully readable returns `SCE_FIBER_ERROR_INVALID` with `errno` preserved, is a host-safety fallback; whether the console faults on those pointers is not measured.
