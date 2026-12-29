# shader

## change [MIMG BY2/BY4 loads]

- [MIMG BY2/BY4 loads](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) and stores: other dimensions, D16/A16, DMASK 0 and, for a DMASK covering N elements, formats other than R8, R16, RG8, R32_UINT and RGBA8_UINT throw; image tables take only loads that fit a dword. Unmeasured on PS5 and in Z swizzle modes. Measured on RDNA2 and gfx1010 ([hardware oracle](../HW_ORACLE.md)), 2D, any T# swizzle: loads read N texels from `x & ~(N - 1)`, or zeros when the mip, `x + N - 1` or y is out of range. Stores write texel x+k while `lane + k < groupTexels`, lane `x & (groupTexels - 1)`, groupTexels the dword's texel count, or nothing at all when `x + N - 1` is past the width end. A DMASK other than R8/R16 0x3 or RG8 0xf (BY2) or R8 0xf (BY4) loads zeros and stores nothing. A DMASK 0 store broke later stores in the same process.
