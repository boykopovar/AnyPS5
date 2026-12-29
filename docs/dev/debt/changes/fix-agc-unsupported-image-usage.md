# libSceAgcDriver

## change [Packed 16-bit textures]

- [Packed 16-bit textures](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp) (libSceAgcDriver) - `5_6_5` (133), `1_5_5_5` (134) and `4_4_4_4` (136) use R5G6B5, A1R5G5B5 and B4G4R4A4, with X in the low bits and `5_6_5` returning X for W. B4G4R4A4 sampling support is required by Vulkan. Lavapipe lacks optional R4G4B4A4. [Storage writes](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) use compatible R16_UINT views, clamp to [0, 1], map NaN to zero and round the exact product to nearest with ties up, as on measured RDNA2. PS5 ties are unmeasured. The backing needs transfer source and destination, sampled and storage usage, plus color attachment usage for attachable formats. With `VK_KHR_portability_subset`, views that change component layouts require `imageViewFormatReinterpretation`. Native packed attachments and R16_UINT-only storage work with it disabled. `4_4` maps to R4G4_UNORM_PACK8 with X in the low nibble.

## add Functional

- [Storage image mip counts](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - mip counts past the extent's full chain are passed to the driver as on main, within the reported image format limit.

- [11_11_10 storage image views](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - creating the default R32_UINT view of an R8G8B8A8_UINT backing can throw on devices without `imageViewFormatReinterpretation`.

- [Raw depth storage backing](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - an R16_UINT retry preserves the typed view when the driver accepts the pair. If both backing formats are refused, the operation reports their formats and usage masks as not implemented.

- [Packed 16-bit texture measurements](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp) (libSceAgcDriver) - PS5 hardware is unmeasured. On RDNA2 (gfx1035), `image_load` and `image_sample_lz` read X, Y, Z and W of `1_5_5_5` and `4_4_4_4` from the low to high fields. `5_6_5` returns X, Y and Z in the same order and the low five bits (X) for W. On RDNA2 (gfx1036, AMD Windows driver 31.0.22044.1), wave64 matched wave32 for all four in 2D T#, and 1D, 3D, 1D-array, 2D-array and cube descriptors read the same fields; for `4_4`, both instructions read X and Y from the low and high nibbles for all 256 bytes. Linear filtering interpolates all four formats. `image_store` to `5_6_5`, `1_5_5_5` and `4_4_4_4` maps NaN to zero, clamps to [0, 1], and rounds the exact product with the field maximum to nearest. A 0.5 tie rounds up in every field, including the 1-bit W of `1_5_5_5`. A `4_4` store left the 1,536-byte texel window unchanged and raised no fault at either wave size.
