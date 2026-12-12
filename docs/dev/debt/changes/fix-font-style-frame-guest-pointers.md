# libSceFont

## add Functional

- [`sceFontStyleFrame*` guest pointer checks](../../../core/libs/prx/libSceFont/src/Style.cpp) (libSceFont) - `sceFontStyleFrameInit`, `sceFontStyleFrameSet*`, `sceFontStyleFrameUnset*`, and `sceFontStyleFrameGet*` compute guest field addresses via `offsetof`, open `GuestArena::HostWrite` before preflighting `GuestWritable_nid_no_patch` across all target fields or outputs, and commit via `GuestCopyOut_nid_no_patch` while preserving `errno`, returning `SCE_FONT_ERROR_INVALID_PARAMETER` with no partial mutation on unwritable or straddling pointers; PS5 firmware faults on inaccessible pointers and its behavior is not measured on a console.
