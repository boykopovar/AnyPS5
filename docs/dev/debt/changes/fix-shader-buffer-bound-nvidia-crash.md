# shader

## add Functional

- [Storage buffer element bounds](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - `boundElements` reads a length of 0 as the most addressable elements with an unsigned minimum and not an `OpSelect` on `OpArrayLength`. The two give the same bound for every length up to that maximum, which a Vulkan buffer range cannot exceed, but NVIDIA's Windows driver 610.88 (RTX 3070) crashes in `vkCreateComputePipelines` (`nvgpucomp64.dll+0x2d564b1`) on a compute shader of PPSA24781 with the `OpSelect`. The cause inside the driver is not known. Closes when: the driver compiles that shader with the `OpSelect`.
