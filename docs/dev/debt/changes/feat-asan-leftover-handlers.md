# libSceAddressSanitizer

## add Functional

- [UBSan vptr and call handlers](../../../core/libs/prx/libSceAddressSanitizer/src/Ubsan.cpp) (libSceAddressSanitizer) - `__ubsan_handle_dynamic_type_cache_miss{,_abort}` and `__ubsan_handle_function_type_mismatch_v1{,_abort}` follow compiler-rt 16.0.6 `ubsan_handlers_cxx.cpp`. Equal RTTI handles stay silent, every other call reports to host stderr without colour, and the `_abort` variant exits 1. The Itanium type-info comparison, the actual-type note and symbolized function names are missing: the callee prints as an address, every cache miss reports, and a location the runtime would symbolize prints the caller address. The PS5 runtime's version and text are not measured on a console.

- [sanitizer report fd](../../../core/libs/prx/libSceAddressSanitizer/src/Asan.cpp) (libSceAddressSanitizer) - `__sanitizer_set_report_fd` stores the integer descriptor carried in the pointer, as `sanitizer_file.cpp` does, and later reports bypass the path sink with raw host writes. Out-of-range descriptors throw. The PS5 runtime's descriptor handling is not measured on a console.
