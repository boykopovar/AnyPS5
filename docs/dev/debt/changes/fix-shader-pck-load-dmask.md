# shader

## add Functional

- [PCK2/PCK4 loads with other masks and wider texels](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ImageInstructions.cpp) - supersedes the refusals in the PCK2/PCK4 loads entry: a mask other than 0x1 writes 0 to each enabled register without reading the image, and R32, RG16 and RGBA8 (also R16 and RG8 for PCK4) UNORM/UINT/SINT load 0. Measured on RDNA2 (gfx1036, HIP, wave32 and wave64), masks 0x2, 0x3, 0x5 and 0xf, plain and mip forms. FLOAT, SRGB, SNORM and scaled formats with wider texels still throw, as do storage reads; a mask other than 0x1 is not checked against the T#, only valid T#s were measured, and gfx1013 is not measured. ([ImagePckN](../../../core/libs/prx/libSceAgcDriver/tests/execution/ImagePckN.cpp))
