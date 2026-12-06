# shader

## add Functional

- [GPU-only image descriptors with custom sampler borders](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) use the bindless heap, which has no draw-local border color. An active lookup with a direct custom-border sampler reports a shader fault on first use. A shader with capturable descriptors can use the per-draw sampler path. Closes when: GPU-only image lookups can use the draw's custom border color.

- [Exact-mode first use of GPU-derived sampler keys](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) reports a shader fault for an unseen key whose sampler address becomes available only on the GPU. Resident keys still resolve, and lazy mode retains deferred miss resolution. Closes when: exact mode can discover and register those sampler keys before the original draw or dispatch.

# libSceAgcDriver

## add Functional

- [Bindless sampled-image heap exhaustion](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) refuses publication when every sampled-image slot is live or retiring and none can be reclaimed. The service keeps the pending work and reports that it has no per-draw fallback. A GPU miss that exceeds the miss ring also reports a shader fault. Closes when: an overflow fallback can resolve GPU-derived descriptor lookups while preserving draw and dispatch side effects.
