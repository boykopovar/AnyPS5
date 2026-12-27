# libSceAddressSanitizer

## change [__asan_addr_is_in_fake_stack, __asan_address_is_poisoned,

- [__asan_current_error_report, __asan_current_error_report_size, __asan_destroy_fake_stack, __asan_register_image_globals, __asan_unregister_image_globals, __ubsan_current_error_report, __ubsan_current_error_report_size](../../../core/libs/prx/libSceAddressSanitizer/Export.cpp) (libSceAddressSanitizer) - names and NIDs verified from pinned [ps5rs stubs](https://github.com/claimore22/ps5rs/tree/5f252a658ff470bcb2b6cd15205fd8ca64ae4477/data/stubs/by_library) (`libSceAddressSanitizer_nosubmission.txt`), with NID match confirmed via `tools/nid_names.py` `compute_nid`. Signatures, parameter layouts, and runtime behavior remain unverified; all paths throw through `NotImplemented_nid_no_patch`.

## add Functional

- [UBSan handlers](../../../core/libs/prx/libSceAddressSanitizer/src/Ubsan.cpp) (libSceAddressSanitizer) - the 40 `__ubsan_handle_*` exports declared in LLVM compiler-rt 16.0.6 `ubsan_handlers.h`, plus `__ubsan_default_options` and the six `__sanitizer_unaligned_*` exports, follow compiler-rt 16.0.6. Reports go to host stderr without colour, `UBSAN_OPTIONS` is not read (default flags), the `pointer points here` note has no memory dump, and a location the runtime would symbolize prints the caller address. The PS5 runtime's version, text and exit status 1 are not measured on a console.
