# libSceAddressSanitizer

## add Functional

- [UBSan handlers](../../../core/libs/prx/libSceAddressSanitizer/src/Ubsan.cpp) (libSceAddressSanitizer) - the 40 `__ubsan_handle_*` exports declared in LLVM compiler-rt 16.0.6 `ubsan_handlers.h`, plus `__ubsan_default_options` and the six `__sanitizer_unaligned_*` exports, follow compiler-rt 16.0.6. Reports go to host stderr without colour, `UBSAN_OPTIONS` is not read (default flags), the `pointer points here` note has no memory dump, and a location the runtime would symbolize prints the caller address. The PS5 runtime's version, text and exit status 1 are not measured on a console.
