# libSceFreeTypeOt

## add Functional

- [FT_New_Face, FT_New_Memory_Face and FT_Open_Face](../../../core/libs/prx/libSceFreeTypeOt/src/LineMetrics.cpp) (libSceFreeTypeOt, NIDs `j-uMQE+unFY`, `40Wa2neSLM0`, `OeNH41MA2Vs`) - console prototypes, the provider's build options and its results are unverified. They call the libSceFreeType wrappers. For a scalable SFNT face whose `OS/2` table sets `fsSelection` bit 7 (`USE_TYPO_METRICS`) they then take `ascender`, `descender`, `height` and `max_advance_height` from `hhea` as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/sfnt/sfobjs.c#L1019-L1053) does, where the bundled 2.15.0 takes the `sTypo` values, and size metrics follow. Other faces are unchanged. A variation font with an `MVAR` table still gets its deltas added to these values when its coordinates change, which 2.4.11 does not do.
