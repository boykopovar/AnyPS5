# libSceCesCs

## change [Converter helpers]

- [Converter helpers](../../../core/libs/prx/libSceCesCs/Export.cpp) (libSceCesCs) - the MBCS and ISO-2022 string converters (`convertString`, `toIso2022`, `fromIso2022`) and `contextProfile` now probe the caller's context, source, output and length pointers through `CesGuest`, answering `CES_ERROR_INVALID_PARAMETER`, `CES_ERROR_INVALID_SRC_BUFFER` or `CES_ERROR_INVALID_DST_BUFFER` instead of faulting the host. A source whose readable bytes end at an inaccessible page is decoded up to that page; a sequence the page cuts short answers `CES_ERROR_INVALID_SRC_BUFFER` rather than `CES_ERROR_SRC_BUFFER_END`. `hasSheetTag` still reads the caller's profile sheet in place, and the GB sheet initialisers (`sceCesUcsProfileInitGbkCp936` and the GB 18030 ones) still write the caller's sheet through `initGbSheet`, so an unmapped profile or sheet still faults. These are host-safety choices, and the console's answer for such a buffer is not measured.
