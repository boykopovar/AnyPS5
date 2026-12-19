# shader

## change [Device fence after atomics]

- [Device fence after atomics](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp) (shader recompiler) - non-LDS atomics emit a device-scope `OpMemoryBarrier`. The compiler that AMD's Windows driver names "AMD proprietary shader compiler" in `driverInfo` lowers `UniformMemory` semantics there to `s_barrier`, so it gets `WorkgroupMemory` semantics on `ScopeDevice` (`deviceAtomicWorkgroupMemoryBarriers`). Vulkan does not specify this for buffer or image visibility; RDNA2 still invalidates its caches ([DivergentDeviceAtomicBarrier.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/DivergentDeviceAtomicBarrier.cpp)). LLPC does not ([AcquireAfterAtomic.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/AcquireAfterAtomic.cpp)), so it keeps the standard semantics. `APS5_NO_ATOMIC_BARRIER=1` drops the barrier. Closes when: standard semantics work without `s_barrier`.
