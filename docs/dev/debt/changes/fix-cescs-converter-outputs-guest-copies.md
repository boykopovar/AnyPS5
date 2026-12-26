# libSceCesCs

## change [Converter helpers]

- [Converter helpers](../../../core/libs/prx/libSceCesCs/Export.cpp) (libSceCesCs) - MBCS and ISO-2022 converters copy context, source, output and length pointers through `CesGuest`. Profile tags, sheet bytes and GB range/UDA bytes are copied in; GB initialisers and `sceCes*UcsProfileSetSbcs` write sheets through `CesGuest`. An unreadable profile answers `CES_ERROR_INVALID_PARAMETER`, an unwritable sheet answers null or `CES_ERROR_INVALID_PROFILE`, a cut source answers `CES_ERROR_INVALID_SRC_BUFFER`, and a GB sheet whose range or UDA byte is unreadable treats that setting as unmapped. These are host-safety choices; the console's answer is unmeasured.
