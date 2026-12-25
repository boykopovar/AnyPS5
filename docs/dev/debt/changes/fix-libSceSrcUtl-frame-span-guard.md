# libSceSrcUtl

## add Functional

- [sceSrcUtilityResample and sceSrcUtilityFlush oversized frame counts](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - the input and output sample spans are probed with `GuestReadable_nid_no_patch`/`GuestWritable_nid_no_patch` before the host frame vectors are allocated, and an allocation that still fails returns `0x815D0001` instead of letting `std::bad_alloc` escape. This is a host-safety fallback, not a console measurement; the console's behaviour for a frame count whose byte span is unmapped is unmeasured.
