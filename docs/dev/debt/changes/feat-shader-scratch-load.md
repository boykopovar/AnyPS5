# shader

## add Functional

- [s_scratch_load translation](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp) - the three decoded forms (`SScratchLoadDword`, `x2`, `x4`, `tools/rdna2_isa_forms.txt` SCRATCH base 12, 13 and 14) read `source0` plus `source1` as the address, and the SPIR-V backend adds the sign-extended 21-bit `memoryOffset` immediate and the per-component displacement from `MemoryInfo`, as `ScratchByteAddress` and `DwordIndex` do for every other scratch access. The base is wave-uniform because `DecodeRdnaSmem` sources it from the SMEM `sbase` SGPR pair. No PS5, GPU or title run verifies the address; the shape follows the ISA form and the sibling `sLoad` path. Closes when: measured on a PS5.