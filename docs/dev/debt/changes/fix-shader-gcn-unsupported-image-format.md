# shader

## add Functional

- [GCN T# formats without a conversion](../../../core/shader/recompiler/RdnaDecoder/src/RdnaDescriptorFormat.cpp) (shader, PS4) - a GCN T# with a nonzero DATA_FORMAT that `GcnImageFormat` does not convert (among them 8_24, 24_8, X24_8_32, GB_GR, BG_RG, FMASK, 4_4, 6_5_5, 1, 1_REVERSED, 32_AS_8 and the UBNORM number formats) is refused as an invalid image descriptor. The names are those of `IMG_DATA_FORMAT` and `IMG_NUM_FORMAT` in Linux's `gfx_7_2_enum.h`.
