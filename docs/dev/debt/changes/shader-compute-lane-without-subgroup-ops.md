# shader

## add Functional

- That host subgroups hold consecutive invocations is assumed, not checked, for a compute module without a subgroup operation: it [takes its lanes](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvSubgroup.cpp) from `LocalInvocationIndex`, not from `SubgroupLocalInvocationId`. In a busy pipeline whose module has neither a subgroup operation nor workgroup memory, the NVIDIA Windows driver (617.42 on an RTX 3050) repeats `SubgroupLocalInvocationId` every 4, 8 or 16 of 32 invocations for about 0.6 s, although the pipeline requires full subgroups and `SubgroupSize` reads 32. The width that the hardware runs then is not measured, nor is a module whose only subgroup operations are dead code that the driver removes.
