# shader

## change [Device fence after atomics]

- [Device fence after atomics](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp) (shader recompiler) - non-LDS atomics emit a device-scope `OpMemoryBarrier`. The compiler that AMD's Windows driver names "AMD proprietary shader compiler" in `driverInfo` lowers `UniformMemory` semantics there to `s_barrier`, so it gets `WorkgroupMemory` semantics on `ScopeDevice` (`deviceAtomicWorkgroupMemoryBarriers`). Vulkan does not specify this for buffer or image visibility; RDNA2 still invalidates its caches ([DivergentDeviceAtomicBarrier.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/DivergentDeviceAtomicBarrier.cpp)). LLPC does not ([AcquireAfterAtomic.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/AcquireAfterAtomic.cpp)), so it keeps the standard semantics. `APS5_NO_ATOMIC_BARRIER=1` drops the barrier. Closes when: standard semantics work without `s_barrier`.

## add Functional

- [Address loads after a device fence](../../../core/shader/recompiler/SpirvBackend/src/SpirvBdaRead.cpp) (shader recompiler) - an address load without GLC is a plain `OpLoad`, also after an atomic's fence and `buffer_gl0_inv`/`buffer_gl1_inv`. GLSL (4.60, 4.10 Memory Qualifiers) lets such a load return a cached value, and the Vulkan memory model counts it as private. NVIDIA's proprietary driver returns the old value, so [AcquireAfterAtomic.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/AcquireAfterAtomic.cpp) skips there. Closes when: loads after a cache invalidation are atomic or use the Vulkan memory model (`MakePointerVisible`), tested on NVIDIA.
