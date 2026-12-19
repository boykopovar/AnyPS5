# shader

## add Functional

- [Wave LDS barriers in wave-mask branches](../../../core/shader/recompiler/SpirvBackend/src/SpirvFlowEmitter.cpp) (shader recompiler) - on a host subgroup narrower than the guest wave when the wave is not spanned (llvmpipe's 8 lanes), a wave-mask branch (`s_cbranch_execz`, `s_cbranch_execnz`, `s_cbranch_vccz`, `s_cbranch_vccnz`) is decided by a ballot over the host subgroup only, so a workgroup-scope wave LDS barrier inside it can be reached by only part of the workgroup, which SPIR-V leaves undefined. This holds for LDS instructions and for flat accesses routed to the shared aperture.
