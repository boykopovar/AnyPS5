# shader

## change The [relative patch index]

- The [relative patch index](../../../core/shader/recompiler/Optimization/src/TessellationLowering.cpp) that hull and domain programs use as data is (PrimitiveID mod PRIM_GRP_SIZE) mod NUM_PATCHES, with the draw-relative instance times the patches per instance added when GE_CNTL.BREAK_WAVE_AT_EOI is clear and the instances share hull threadgroups. The hull hands that instance to the domain as a patch output at location 29, unless its own outputs reach that location or it reads no control points, whose size places the local stage's instance. A domain that needs the instance then throws when it is compiled if its own inputs reach that location too, otherwise the draw throws when it compares the two interfaces. Either stage that needs the instance without shaderDrawParameters throws. Unmeasured on hardware; PPSA26344 programs 64 primitives for 63 patches.
