# libSceVideoOut

## change [sceVideoOutGetVblankStatus]

- [sceVideoOutGetVblankStatus](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - the third 64-bit word (`reserved` in [SceTypes.hpp](../../../core/libs/SceTypes.hpp)) holds the TSC of the moment the vblank was due; the pre-vblank one stays 0. All times are those of the 59.94 or 119.88 Hz schedule, because a PS5 on 12.40 (application process) reports vblanks 16683 us apart. With `APS5_PAUSE_CLOCK_FOR_PIPELINES=1` vblanks go on in real time while the guest's clocks stand still. A flip that was ready before its vblank reports the vblank's time, a later one the time of its release; the late case is not measured on a console. On firmware 11.60 (payload process, #16584) the third word ran at the `rdtsc` rate, about 6 ms behind it, as the TSC of the latest vblank would. Not compared with `rdtsc` in a title process; the pre-vblank word is not measured. Closes when: both are measured
