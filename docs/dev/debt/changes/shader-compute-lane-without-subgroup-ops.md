# shader

## add Functional

- A compute module that holds no subgroup operation [takes its lanes](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvSubgroup.cpp) from `LocalInvocationIndex` instead of `SubgroupLocalInvocationId`, assuming subgroups hold consecutive invocations. NVIDIA's Windows driver (617.42 on an RTX 3050) runs a busy compute pipeline at 4, 8 and 16 lanes per subgroup for about 0.6 s, although the pipeline requires full subgroups, unless its module has a subgroup operation or workgroup memory. A module whose only subgroup operations are dead code that the driver removes is not measured.
