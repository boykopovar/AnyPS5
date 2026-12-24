# libSceAgcDriver

## change [Native multisampled depth import]

- [Native multisampled depth import](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - refuses an HTILE that is not pipe-aligned (`0x2af` bit 18 is zero) and holds more than one distinct word: which tile each word describes is not decoded for that layout. When every word is the same, their order proves nothing else, so such an HTILE is imported if that word proves the depth and stencil clear. Sonic Superstars (PPSA06888) uses the layout with iterate-256 also off (`DB_Z_INFO` bit 20 is zero) on its 2x depth targets; the title was not run with this. The range is 4 KiB per 256x256 block, the meta block of AMD Addrlib's `Gfx10Lib::GetMetaBlkSize` without pipe alignment; not measured on console hardware. One-sample targets do not read bit 18 and always use the pipe-aligned size.

## change [HtileFillCovers]

- [HtileFillCovers](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a fill is taken to cover a depth surface's whole HTILE when it spans 32 KiB per 1024x512 pixel block from DB_HTILE_DATA_BASE, the pipe-aligned SW_64KB_Z_X metadata extent AMD PAL's gfx10 addrlib gives for GB_ADDR_CONFIG 0x00100044 (1-8 samples, D16/D32). A multisampled target whose HTILE is not pipe-aligned (`0x2af` bit 18 is zero) takes 4 KiB per 256x256 block. A PS4 depth target's HTILE spans 16 KiB per 512x512 pixel block, the macro tile addrlib's CI `ComputeTileDataWidthAndHeight` gives for 32-bit HTILE words, 16384 cache bits and the 8 pipes of P8_32x32_16x16, and the size a PS4 title's clears fill for 512x512, 2048x1152 and 4096x4096 targets; other metadata layouts are not decoded. A partial fill is ignored (the surface keeps its contents); not measured on the console.

## add Functional

- [Metadata of a resident multisampled texture](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a sampled or storage T# takes the resident host image of the same address, extent, samples and format without comparing its metadata address or HTILE layout (`META_PIPE_ALIGNED`) with those the image was built from. A title that describes one Z64KBX surface with two HTILE ranges gets the image as the first range's fills left it, where the hardware would read the range the T# names. No title is known to do that.
