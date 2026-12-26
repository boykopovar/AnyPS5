# libSceSrcUtl

## change [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample]

- [sceSrcUtilityCreateEx, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx, sceSrcUtilityFinalize, sceSrcUtilityDeleteEx, sceSrcUtilityFlush and sceSrcUtilityResample](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - execute end-to-end sample rate conversion through AJM codec 19 (`libswresample`), preserving firmware 13.42 argument validation and the 0x9678-byte handle layout (`0xDEADBEEFBAADF00D` at 0x9470, priority at 0x2C, state at 0x30, AJM context at 0x9478). AJM validates modes 0, 1 and 2 and uses the same default `SwrContext` filter settings for all three. The console's mode-specific filter settings and the remaining handle fields are unmeasured. Closes when: measured on a PS5.

## change [sceSrcUtilityFinalize, sceSrcUtilityFlush, sceSrcUtilityGetDelaySamples, sceSrcUtilityInitialize, sceSrcUtilityInitializeEx and sceSrcUtilityResample]

- [sceSrcUtilityGetDelaySamples](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - `int (int inputRate, int outputRate)` returns the delay of the resampler AnyPS5 runs, not the console's: the output samples a one-channel handle for the pair (AJM codec 19, `libswresample`) still holds after exactly one second of input, measured once per pair; `sceSrcUtilityFlush` then returns them. `libswresample` aligns its first output sample with the first input sample, so these samples come from the flush at the end, not as leading silence: a title that drops that many leading samples loses that much audio. The checks follow firmware 13.42 ([reading](https://github.com/boykopovar/AnyPS5/issues/21839#issuecomment-6939058941), disassembly only): `0x815D0004` for an input rate it does not take, then `0x815D0005` for an output rate. A PS5 process also reads the compiled SDK version and returns that call's error; the version does not change the delay here.

## remove [sceSrcUtilityCreateEx, sceSrcUtilityDeleteEx and sceSrcUtilityTerminateEx]
