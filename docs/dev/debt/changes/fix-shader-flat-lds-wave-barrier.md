# shader

## add Functional

- [Wave LDS ordering of flat stores](../../../core/shader/recompiler/SpirvBackend/src/SpirvEmitter.cpp) (shader recompiler) - `WaveLdsScope` counts only LDS instructions as LDS writes, so a compute program whose only LDS writes are flat stores or atomics routed to the shared aperture gets no wave LDS barriers. Where a guest wave is wider than a host subgroup (llvmpipe's 8 lanes), another lane's flat or LDS read can then miss the write. No test checks cross-lane ordering in such a program.
- [Wave LDS barriers in wave-mask branches](../../../core/shader/recompiler/SpirvBackend/src/SpirvFlowEmitter.cpp) (shader recompiler) - on a host subgroup narrower than the guest wave when the wave is not spanned (llvmpipe's 8 lanes), a wave-mask branch (`s_cbranch_execz`, `s_cbranch_execnz`, `s_cbranch_vccz`, `s_cbranch_vccnz`) is decided by a ballot over the host subgroup only, so a workgroup-scope wave LDS barrier inside it can be reached by only part of the workgroup, which SPIR-V leaves undefined. This holds for LDS instructions and for flat accesses routed to the shared aperture.
