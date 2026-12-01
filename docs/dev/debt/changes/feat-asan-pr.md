# libSceAddressSanitizer

## remove [__asan_addr_is_in_fake_stack,

## add Functional

- [Export.cpp](../../../core/libs/prx/libSceAddressSanitizer/Export.cpp) (libSceAddressSanitizer) - implements a stateful software ASan/UBSan runtime backed by `GuestHeap` and a software poison interval map rather than hardware shadow memory; exact console redzone layouts, shadow mapping constants, and abort behaviour remain unverified. Closes when: measured on a PS5
- [__asan_option_detect_stack_use_after_return](../../../core/libs/prx/libSceAddressSanitizer/Export.cpp) and [__ubsan_vptr_type_cache](../../../core/libs/prx/libSceAddressSanitizer/Export.cpp) (libSceAddressSanitizer) - kept as `APS5_VABI` function exports rather than data symbols until console binary relocation expectations are verified. Closes when: measured on a PS5
