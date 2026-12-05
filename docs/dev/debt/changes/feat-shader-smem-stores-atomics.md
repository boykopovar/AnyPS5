# shader

## add Functional

- [Scalar stores and atomics](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp) need gfx1013 measurements of descriptor bounds, dword alignment, caching and writeback. Scratch stores throw until scalar offsets can be mapped into the guest wave's scratch storage. The [LLVM GFX10 encodings](https://github.com/llvm/llvm-project/blob/llvmorg-19.1.0/llvm/lib/Target/AMDGPU/SMInstructions.td#L1155-L1330) and [AMD Vega ISA sections 7.2.1–7.2.2](https://docs.amd.com/api/khub/documents/7wRUzLpZ~JcaXrupC32ZVA/content#page=54) describe the operands and operations. The host must be able to elect one invocation across the guest wave, so hull shaders, whose lane id is the control point and repeats per patch, refuse them. X2 atomics require `shaderBufferInt64Atomics`.
