# shader

## change [MIMG BY2/BY4 loads]

- [MIMG BY2/BY4 loads](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_load[_mip]_by2/by4`): formats other than 8-bit R8, 16-bit R16 (BY2) and 8-bit RG8 (BY2), other masks and dimensions, and D16/A16 throw; image tables keep these restrictions. Measured on RDNA2 ([hardware oracle](../HW_ORACLE.md), gfx1035; swizzles on gfx1036), 2D: N texels from `x & ~(N - 1)` on row y, whatever the T# swizzle (unmeasured in Z swizzle modes); every register is zero when the mip, `x + N - 1` or y is out of range, and for texels that do not fit N to a dword. The stores (0x52, 0x53, 0x5a, 0x5b; gfx1036) write texel x+k from the unaligned x while `lane + k < groupTexels`, lane `x & (groupTexels - 1)`, groupTexels the dword's texel count; the width-end gate is all-or-nothing. A holed or inexact DMASK writes nothing on hardware but throws here, as does a non-identity swizzle on a store.
