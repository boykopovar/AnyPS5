# libSceGnmDriver

## add Unknown function info

- [libSceGnmDriver fixed-size packet writers on unwritable buffers](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - `sceGnmInsertPopMarker`, `sceGnmInsertDingDongMarker`, `sceGnmInsertWaitFlipDone`, `sceGnmDispatchInitDefaultHardwareState`, `sceGnmSetEmbeddedPsShader` and `sceGnmSetEmbeddedVsShader` build the packet on the host and return -1 when the command buffer is unwritable, as the Neo provider's `WriteCommandBuffer` does. A host-safety fallback: console behaviour on unmapped memory is unmeasured.
