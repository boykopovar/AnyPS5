# shader

## add Unknown function info

- [GCN MUBUF ADDR64](../../../core/shader/recompiler/Translation/src/MemoryInstructions/MemoryResourceHelpers.cpp) (shader, PS4) - not measured on GCN hardware. An untyped load or store adds the 44-bit V# base, the 64-bit VADDR pair, SOFFSET and the instruction offset, and ignores the V#'s stride and NUM_RECORDS, as AMD's [Southern Islands ISA manual](https://www.x.org/docs/AMD/old/AMD_Southern_Islands_Instruction_Set_Architecture.pdf) (8.1.3) gives the address, without range checking; LLVM adds the V# base to VADDR the same way ([SIInstrInfo.cpp](https://github.com/llvm/llvm-project/blob/48d0dc8f61a7680190a144ef89bd80543c0ec4f9/llvm/lib/Target/AMDGPU/SIInstrInfo.cpp#L8116-L8152)). The manual forbids ADD_TID_ENABLE with ADDR64; a V# that sets it is not refused. Formatted and atomic accesses, OFFEN, IDXEN, LDS or TFE together with ADDR64, and MTBUF ADDR64 throw.
