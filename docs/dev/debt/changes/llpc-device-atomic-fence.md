# shader

## change [Device fence after atomics]

- [Device fence after atomics](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp) (shader recompiler) - non-LDS atomics emit a device-scope `OpMemoryBarrier`. The compiler that AMD's Windows driver names "AMD proprietary shader compiler" in `driverInfo` lowers `UniformMemory` semantics there to `s_barrier`, so it gets `WorkgroupMemory` semantics on `ScopeDevice` (`deviceAtomicWorkgroupMemoryBarriers`). Vulkan does not specify this for buffer or image visibility; RDNA2 still invalidates its caches ([DivergentDeviceAtomicBarrier.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/DivergentDeviceAtomicBarrier.cpp)). LLPC does not ([AcquireAfterAtomic.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/AcquireAfterAtomic.cpp)), so it keeps the standard semantics. `APS5_NO_ATOMIC_BARRIER=1` drops the barrier. Closes when: standard semantics work without `s_barrier`.

## add Functional

- [Address loads after a device fence](../../../core/shader/recompiler/SpirvBackend/src/SpirvBdaRead.cpp) (shader recompiler) - in a program with a cache invalidation (`buffer_gl0_inv`, `buffer_gl1_inv`) and memory atomics or GLC/DLC accesses, an aligned 32-bit address load without GLC is a device-scope `OpAtomicLoad`, but 8-bit, 16-bit and unaligned loads are byte loads with `Volatile`. The Vulkan memory model counts those as private, so no specification promises that they return the new value. [AcquireAfterAtomic.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/AcquireAfterAtomic.cpp) covers only the 32-bit load. Closes when: the byte loads after a cache invalidation are atomic or use the Vulkan memory model (`MakePointerVisible`), tested on NVIDIA.
