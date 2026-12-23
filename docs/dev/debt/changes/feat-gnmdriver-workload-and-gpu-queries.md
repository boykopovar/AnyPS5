# libSceGnmDriver

## add Functional

- [Workload stream and queue exports](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - three `_nid_disambig1` exports answer as the Neo provider's copies do, following the PS4 13.52 `libSceGnmDriver.sprx` and `libSceGnmDriverForNeoMode.sprx`, which hold these bodies byte for byte (read from disassembly, not measured on a console). `sceGnmDestroyWorkloadStream` answers 1 for a stream of 0 or 16 and above and 0 for 1 to 15. `sceGnmGetNumTcaUnits` answers 2. `sceGnmRequestFlipAndSubmitDoneForWorkload` answers the too-small status below 0x100 words and the unavailable status above. No GPU state is modelled, so every answer is a constant.

- [Constant GPU query exports](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - eight `_nid_disambig1` exports answer as the Neo provider's copies do, from the same 13.52 disassembly, which holds these bodies byte for byte (read from disassembly, not measured on a console). `sceGnmGetGpuBlockStatus`, `sceGnmGetGpuInfoStatus`, `sceGnmGetLastWaitedAddress`, `sceGnmGetProtectionFaultTimeStamp`, `sceGnmGetShaderProgramBaseAddress`, `sceGnmGetShaderStatus` and `sceGnmInsertThreadTraceMarker` answer 0, and `sceGnmSetWaveLimitMultipliers` answers 1. No GPU state is modelled, so every answer is a constant.
