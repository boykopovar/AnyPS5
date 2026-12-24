# libSceAgcDriver

## change [Native multisampled depth import]

- [Native multisampled depth import](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - refuses an HTILE that is not pipe-aligned (`0x2af` bit 18 is zero) and holds more than one word: which tile each word describes is not decoded for that layout. When every word is the same, their order proves nothing else, so such an HTILE is imported if that word proves the depth and stencil clear. Sonic Superstars (PPSA06888) uses the layout with iterate-256 also off (`DB_Z_INFO` bit 20 is zero) on its 2x depth targets; the title was not run with this. The range is 4 KiB per 256x256 block, the meta block of AMD Addrlib's `Gfx10Lib::GetMetaBlkSize` without pipe alignment; not measured on console hardware. One-sample targets do not read bit 18 and always use the pipe-aligned size.

## change [Native multisampled depth sampling]

- [Native multisampled depth sampling](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) throws for other formats or sample counts, arrays, mips, raw bits, storage, arbitrary guest depth, other metadata, a mixed non-pipe-aligned HTILE, a depth-only HTILE with VRS, and four-bit VRS, which overloads SR1 (two-bit VRS follows AMD PAL `Gfx9Htile::GetInitialValue`). Eligibility is set once, before the first host clear: every HTILE word must prove one clear of 0 or 1 and, with the stencil in HTILE, SMem 0; with a depth-only HTILE the stencil is the plane's own bytes, and an uneven plane throws without the no-HTILE import features or on PS4. Guest or external GPU writes, partial or unproven HTILE fills and clears, HTILE mask clears with stencil and, where host imports are compared (Windows, some Linux), queued fills over 64 KiB refuse sampling. Recompression after an observed expand is missed. HTILE clear words, the guest-read retire and PS5 equivalence are not measured.

## add Functional

- [Metadata of a resident multisampled texture](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a sampled or storage T# takes the resident host image of the same address, extent, samples and format without comparing its metadata address or HTILE layout (`META_PIPE_ALIGNED`) with those the image was built from. A title that describes one Z64KBX surface with two HTILE ranges gets the image as the first range's fills left it, where the hardware would read the range the T# names. No title is known to do that.
