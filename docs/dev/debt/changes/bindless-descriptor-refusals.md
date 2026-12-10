# shader

## add Functional

- [GPU-only image descriptors with custom sampler borders](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) use the bindless heap, which has no draw-local border color. An active lookup with a direct custom-border sampler reports a shader fault on first use. A shader with capturable descriptors can use the per-draw sampler path, unless the same stage also reads a GPU-only descriptor: that stage stays on the heap, and its custom-border lookup faults as well. Closes when: GPU-only image lookups can use the draw's custom border color, or one stage can bind its custom-border pairs per draw and its GPU-only pairs through the heap.

- [Exact-mode first use of GPU-derived sampler keys](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) reports a shader fault for an unseen key whose sampler address becomes available only on the GPU. Resident keys still resolve, and lazy mode retains deferred miss resolution. Closes when: exact mode can discover and register those sampler keys before the original draw or dispatch.

- [Helper lanes in bindless quad sampling loops](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (shader recompiler) - an implicit-LOD sample or LOD query through the bindless heap in a pixel program loops over the distinct descriptor tuples of each quad, picking the next tuple from a subgroup ballot of the lanes still pending. Pixel programs do not declare `MaximallyReconvergesKHR`, and [non-quad subgroup operations may treat helper invocations as inactive](https://docs.vulkan.org/glslext/latest/glslext/khr/GL_KHR_shader_subgroup.html), so a tuple that only a helper lane of the quad uses can be left out of every pick: that helper ends the loop holding zero, and a later derivative-based operation of a covered lane in the same quad reads that zero. Broadcasting each lane's pending flag with quad operations would include helpers but reads lanes that `OpKill` removed, which can keep the loop running. Closes when: helper lanes take part in the pick on devices without quad control or maximal reconvergence, or their result gets a defined value before a derivative reads it.

# libSceAgcDriver

## add Functional

- [Bindless sampled-image heap exhaustion](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) refuses publication when every sampled-image slot is live or retiring and none can be reclaimed. The service keeps the pending work and reports that it has no per-draw fallback. A GPU miss that exceeds the miss ring also reports a shader fault. Closes when: an overflow fallback can resolve GPU-derived descriptor lookups while preserving draw and dispatch side effects.

- [Eviction of keys reached through misses](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) keeps entries that a served table reaches only through GPU misses (every entry in lazy mode, GPU-derived keys in exact mode) while other idle entries remain. When nothing else can be retired, the oldest of them goes, because the service cannot tell which of them the batch still reads. A later lookup of such a key misses and reads zero until the next Serve resolves it again. Closes when: the GPU reports which resident keys a batch read.
