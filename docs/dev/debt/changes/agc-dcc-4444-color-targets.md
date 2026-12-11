# libSceAgcDriver

## add Functional

- [DCC 4_4_4_4 color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - not measured on a console. Multisampled and mipmapped DCC 4_4_4_4 UNORM targets throw. The resident R16_UINT image of a one-sample, one-mip target expands the 0001 and 1110 clear codes as one channel (0xffff and 0, not four nibbles): a draw or a CB fast-clear eliminate or DCC decompress that binds the target first stores the four-nibble clear into its texels, but a storage or sampled use of that image before then sees the one-channel value, and a write through it keeps that value. A read of the surface as a 4_4_4_4 texture (B4G4R4A4_UNORM_PACK16) under 0001, 1110 or 1111 keys reads the stored texels instead of the clear value. A draw or a CB fast-clear eliminate or DCC decompress that would expand 0001 or 1110 keys into the texels throws when the key range is not writable.
