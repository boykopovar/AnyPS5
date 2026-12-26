# libSceFreeType

## change [FT_Stroker_ExportBorder, FT_Stroker_Export]

- [FT_Stroker_ExportBorder, FT_Stroker_Export](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signatures, FreeType version and behavior are unverified. On Windows the wrapper remembers each successful border count without counting during export, appends the selected, counted borders in FreeType order, widens native 32-bit coordinates to guest 64-bit coordinates, and offsets contour ends by the original point count. Modifying a counted stroke requires counting again; stale counts, inaccessible output storage and sums above the 16-bit count limit throw before writing. The caller still supplies the arrays with room for the append. On LP64 hosts the wrapper forwards to [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c#L1938-L2041), including native count wrap. Windows tests compare both exports with native FreeType, not a console.

# libSceFreeTypeOt

## change [FT_Stroker_Export]

- [FT_Stroker_Export](../../../core/libs/prx/libSceFreeTypeOt/src/Stroker.cpp) (libSceFreeTypeOt, NID `2rcvKZfm5rI`) - part of the FreeType 2.4.11 stroker described at FT_Stroker_New.

## change [FT_Stroker_ExportBorder and FT_Stroker_ParseOutline]

- [FT_Stroker_ExportBorder and FT_Stroker_ParseOutline](../../../core/libs/prx/libSceFreeTypeOt/src/Stroker.cpp) (libSceFreeTypeOt, NIDs `7cIS2cFG3PE`, `RvFx7dv9ThU`) - part of the FreeType 2.4.11 stroker described at FT_Stroker_New.
