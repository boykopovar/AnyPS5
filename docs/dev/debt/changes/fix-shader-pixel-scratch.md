# shader

## add Functional

- [Pixel scratch in function storage](../../../core/shader/recompiler/Optimization/src/PixelScratchLowerer.cpp) (shader recompiler) - a pixel load or store through an ADD_TID V# whose SOFFSET is the scratch wave offset is private to its lane, so it uses a Function array. The guest ring receives no data. SWIZZLE_ENABLE is assumed when word 1 is loaded at run time. A constant word 1 without it, indexed, formatted and atomic accesses, and a SOFFSET computed from the offset, throw.
- [Other uses of the pixel scratch wave offset](../../../core/shader/recompiler/Optimization/src/PixelScratchLowerer.cpp) (shader recompiler) - they read zero, including an access through a V# whose word 3 is not constant. The recompiler prints how many there are.
