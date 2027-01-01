# libSceNpCommon

## change [sce::np::Time]

- [sce::np::Time](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - `AddMicroSeconds`, `AddSeconds`, `AddMinutes`, `AddHours`, `AddDays` and both `operator+` call `GuestFault_nid_no_patch` when the libSceRtc add fails, where the module asserts and calls `sceNpPanic`. The adds wrap, so only a null or inaccessible time fails; the module was not run with one. `AddHours` and `AddDays` take a 64-bit count but keep its low 32 bits, because the libSceRtc calls take 32-bit counts; the comparison operators compare the ticks unsigned. These follow `libSceNpCommon.sprx` of firmware 13.60, read from disassembly, not measured on a console.
