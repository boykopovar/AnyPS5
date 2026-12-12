# shader

## add Functional

- [s_scratch_load translation](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp) - the three decoded forms (`SScratchLoadDword`, `x2`, `x4`, `tools/rdna2_isa_forms.txt` SCRATCH base 12, 13 and 14) add the SMEM `sbase` pair (an SGPR pair, or VCC `s106:107` when `sbase` encodes it) to `soffset` as a 64-bit sum: the low word carries into the high word, and a negative `soffset` sign-extends into it. The SPIR-V backend then adds the sign-extended 21-bit `memoryOffset` immediate and the per-component displacement from `MemoryInfo`, as `ScratchByteAddress` and `DwordIndex` do for every other scratch access. The base is wave-uniform because `DecodeRdnaSmem` sources it from the SMEM `sbase` pair. No PS5, GPU or title run verifies the address, its carry or its sign extension; the shape follows the ISA form and the sibling `sLoad` path. Closes when: measured on a PS5.
