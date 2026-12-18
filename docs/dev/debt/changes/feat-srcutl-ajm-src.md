# libSceSrcUtl

## change [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample]

- [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - execute end-to-end sample rate conversion through AJM codec 19 (`libswresample`), preserving firmware 13.42 argument validation and the 0x9678-byte handle layout (`0xDEADBEEFBAADF00D` at 0x9470, priority at 0x2C, state at 0x30, AJM context at 0x9478). AJM validates modes 0, 1 and 2 and uses the same default `SwrContext` filter settings for all three. The console's mode-specific filter settings and the remaining handle fields are unmeasured. Closes when: measured on a PS5.

## change [sceSrcUtilityFinalize, sceSrcUtilityFlush, sceSrcUtilityGetDelaySamples, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx and sceSrcUtilityResample]

- [sceSrcUtilityGetDelaySamples](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - throws through `NotImplemented_nid_no_patch` after validating the initialized handle and output pointer; left unimplemented to avoid overlapping with open PR #22326.

## remove [sceSrcUtilityCreateEx, sceSrcUtilityDeleteEx and sceSrcUtilityTerminateEx]
