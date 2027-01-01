# shader

## add Functional

- [Release before atomics only](../../../core/shader/recompiler/SpirvBackend/src/SpirvFlowEmitter.cpp) (shader recompiler) - `s_waitcnt_vscnt` emits a device-scope `OpMemoryBarrier` only in programs with a store and a buffer, address or image atomic (not LDS or GDS), and none where a spanned wave already gets a workgroup-scope `OpControlBarrier`, which does not order stores for other workgroups. A program that publishes its stores with a plain GLC store instead of an atomic gets no ordering at the wait. On drivers that need `deviceAtomicWorkgroupMemoryBarriers` (AMD proprietary), the barrier outside pixel shaders has workgroup memory semantics, which Vulkan does not guarantee to order buffer or image stores; this is not checked on AMD hardware. Closes when: the wait orders stores before GLC stores and GDS atomics, and for other workgroups, on every driver.
