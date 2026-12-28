# libSceSystemGesture

## add Functional

- [sceSystemGestureGetPrimitiveTouchEvents](../../../core/libs/prx/libSceSystemGesture/Export.cpp) (libSceSystemGesture) - checking `numberOfEvent` and, when `reported > 0`, `eventBuffer` with `GuestWritable_nid_no_patch` before writing either output and returning `0x80890001` when either is unwritable is a host-safety fallback; console behavior on unmapped or read-only pointers is unmeasured. A concurrent protection change between the precheck and `GuestCopyOut_nid_no_patch` can still leave a partial write.
