# shader

## add Functional

- [Run-time buffer descriptors](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp) - `SpirvTarget::runtimeBufferDescriptors` is off by default and no caller sets it. It compiles every buffer access of a program through the run-time V# decode (`gpuDescriptor`) and refuses a program that reads a vertex attribute, because the host vertex input state reads that attribute's V#, not the shader. `agc_driver_buffer_descriptor_differential` compares it with the specialized path in compute shaders only, so registration modules, which only fragment shaders emit, are not compared; the differences it finds are the next entry and the specialized buffer binding range entry in [libSceAgcDriver](libSceAgcDriver.md).
- [Invalid run-time buffer descriptors](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) - a formatted load through a V# with DATA_FORMAT 0 reads zero on the specialized path but stops the invocation with an invalid-descriptor fault on the run-time descriptor path. A V# with a nonzero TYPE, or a formatted load with a reserved DST_SEL (2 or 3), is refused when the specialized module is built and stops the invocation on the run-time path. The exception is a store-only V# with TYPE 2 or 3 and a DATA_FORMAT up to 32_32_32_32: the specialized path zeroes it (`disabledBufferAccesses`), so its stores write nothing on either path. Which result the console gives is not measured.

# libSceAgcDriver

## add Functional

- [Specialized buffer binding range](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) - a specialized buffer is bound over `stride × NUM_RECORDS` bytes (`NUM_RECORDS` bytes at stride 0), and its loads read zero and its stores are dropped past that range. The buffer decode it shares with the run-time descriptor path counts some of those accesses in bounds: OOB_SELECT 1 and 2 accesses past the range, swizzled accesses, accesses moved by SOFFSET, and OOB_SELECT 3 accesses whose index × stride lies past it. The run-time descriptor path (`SpirvTarget::runtimeBufferDescriptors`, see [shader](shader.md)) reads and writes guest memory there. Which result the console gives is not measured.
