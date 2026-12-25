# libSceAcm

## add Functional

- [Multiple ACM command buffers](../../../core/libs/prx/libSceAcm/Export.cpp) execute supported transforms in submitted order and report one synchronous completion. A list with unsupported commands uses the existing no-execution compatibility behavior. Native scheduling and completion of mixed DSP commands are unverified.
