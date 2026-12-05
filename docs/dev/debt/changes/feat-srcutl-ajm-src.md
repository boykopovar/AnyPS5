# libSceSrcUtl

## change [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample]

- [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - execute end-to-end sample rate conversion through AJM codec 19 (`libswresample`), preserving firmware 13.42 argument validation and the 0x9678-byte handle layout (`0xDEADBEEFBAADF00D` at 0x9470, priority at 0x2C, state at 0x30, AJM context at 0x9478). AJM validates modes 0, 1 and 2 and uses the same default `SwrContext` filter settings for all three. The console's mode-specific filter settings and the remaining handle fields are unmeasured. Closes when: measured on a PS5.

## change [sceSrcUtilityFinalize, sceSrcUtilityFlush, sceSrcUtilityGetDelaySamples, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx and sceSrcUtilityResample]

- [sceSrcUtilityGetDelaySamples](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - `int (int inputRate, int outputRate)` returns the delay in samples from firmware 13.42's 44-entry table ([reading](https://github.com/boykopovar/AnyPS5/issues/21839#issuecomment-6939058941), disassembly only, not run on a console): `0x815D0004` for an input rate not in it, then `0x815D0005` for an output rate not listed with that input rate. A PS4 process gets the table value. Otherwise a failing `sceKernelGetProsperoCompiledSdkVersion` returns its error, and a title built with SDK 5.00 or later gets the module's six overrides (22050 to 96000 160, 22050 to 192000 324, 24000 to 44100 60, 44100 to 192000 160, 176400 to 44100 22, 192000 to 48000 22). The delay is the firmware's, not that of the `libswresample` filter AnyPS5 runs.

## change [sceSrcUtilityCreateEx, sceSrcUtilityDeleteEx and sceSrcUtilityTerminateEx]

- [sceSrcUtilityTerminateEx](../../../core/libs/prx/libSceSrcUtl/Export.cpp) throws through `NotImplemented_nid_no_patch` for every input (its null path returns without setting a result). Name and NID are bound by the [13.60 firmware inventory](https://github.com/xdCloudy/PS5-13.60-Function-Stub-Library/blob/bfec40deb4c47a17d7603ee2bc79aa6862c0c56b/data/firmware-13.60/libscesrcutl-970010b531.jsonl); the parameterless `int` declaration is an import-resolution placeholder, not a confirmed ABI signature.
