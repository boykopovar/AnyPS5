# libSceAgcDriver

## change [sceAgcDriverIsCaptureInProgress, sceAgcDriverIsTraceInProgress, sceAgcDriverIsSubmitValidationEnabled]

- [sceAgcDriverIsCaptureInProgress, sceAgcDriverIsTraceInProgress, sceAgcDriverIsSubmitValidationEnabled](../../../core/libs/prx/libSceAgcDriver/State/src/Status.cpp) (libSceAgcDriver) - return false in all cases. A PS5 (firmware 11.60, payload process, one run) returned 0 from all three, with no GPU work submitted. The values during a capture or a trace, with submit validation enabled and in a title process were not measured, and what titles do with the result is unknown: the title code only turns it into a bool and returns it.
