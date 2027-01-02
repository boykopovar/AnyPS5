# shader

## add Functional

- [64-bit inline constants](../../../core/shader/recompiler/Translation/src/TranslationContext/SubwordPacking.cpp) (shader recompiler) - a 64-bit operand reads float inline constants 240-247 as the double of the same value and 248, 1/(2π), as `0x3fc45f306dc9c882`, as the inline-constant table of the RDNA 2 ISA (sections 5.2 and 6.2) gives it and LLVM's `AMDGPU::isInlinableLiteral64` accepts it. Checked on lavapipe only, not measured on gfx1013 hardware or a console.
