# shader

## add Functional

- [BDA fault write mask](../../../core/shader/recompiler/SpirvBackend/src/SpirvBdaFault.cpp) (shader recompiler) - a compute program that must keep faulting invocations running, for a workgroup barrier or the host barriers that order LDS across invocations, sets a fault flag per lane and masks that lane's later guest writes, atomics and exports, as [agc_driver_bda_span_reads](../../../core/libs/prx/libSceAgcDriver/tests/execution/BdaSpanReads.cpp) checks. Hull and mesh programs with barriers, and pixel programs with `v_readlane_b32`/`v_writelane_b32`, still use the non-stopping fault protocol without this mask, so a faulted lane there can still write. The console's fault behavior for those stages is not measured.
