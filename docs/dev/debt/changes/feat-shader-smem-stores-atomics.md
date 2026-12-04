# shader

## add Functional

- [Scalar stores and atomics](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp) need gfx1013 measurements of descriptor bounds, dword address rounding, caching and writeback. Scratch stores throw until the scalar offsets can be mapped to the guest wave's scratch storage. The [LLVM GFX10 encodings](https://github.com/llvm/llvm-project/blob/llvmorg-19.1.0/llvm/lib/Target/AMDGPU/SMInstructions.td#L1155-L1330) and [AMD Vega ISA, sections 7.2.1–7.2.2](https://docs.amd.com/api/khub/documents/7wRUzLpZ~JcaXrupC32ZVA/content#page=54) define the operands and scalar operations. An elected invocation executes each store or atomic independently of guest EXEC, excluding pixel helpers. With GLC the atomic broadcasts the old value. Raw forms use a global address and buffer forms use a V# storage buffer.
