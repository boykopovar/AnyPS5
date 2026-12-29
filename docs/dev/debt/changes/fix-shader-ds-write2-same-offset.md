# shader

## add Unknown function info

- [Paired LDS and GDS writes to one address](../../../core/shader/recompiler/Translation/src/MemoryInstructions/SharedMemoryInstructions.cpp) (shader recompiler) - the PS5's gfx1013 is not measured. `ds_write2_b32`, `ds_write2st64_b32`, `ds_write2_b64` and `ds_write2st64_b64` with equal offsets leave the second data operand in memory. Measured on RDNA3.5 (gfx1150, Linux ROCr) through the [hardware oracle](../HW_ORACLE.md) in wave32, 32 of 32 lanes for each form. The GDS forms use the same rule and are not measured.
