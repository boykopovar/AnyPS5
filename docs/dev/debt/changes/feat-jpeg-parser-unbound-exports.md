# libSceJpegParser

## add Unknown function info

- [947b0wgy+oo, EU-X+AriMlg and mQgXX9lB5f8](../../../core/libs/prx/libSceJpegParser/Thumbnail.cpp) (libSceJpegParser) - 13.42, #21873 (parts 6, [8](https://github.com/boykopovar/AnyPS5/issues/21873#issuecomment-6962328618), 10; disassembly, not console). EU-X+AriMlg returns 0x809D4054. 947b0wgy+oo ([WriteMetadata.cpp](../../../core/libs/prx/libSceJpegParser/WriteMetadata.cpp)) rewrites one existing Exif APP1; throws on non-Exif (ImageUtil), multiple Exif APP1, MPF, mixed nonzero getters, chained IFDs, non-allowlisted TIFF/EXIF tags, copied payloads over APP1 limit, unsupported MakerNotes, malformed dirs, APP1 >65535. Empty title writes count 2; empty MakerNote omits frames (0 if none); title-only adds one zero (multiple trailing zeros re-parse). Requires same filesystem, no concurrent external file changes, no stale temp; file-mode, revalidation, Cronos unverified. mQgXX9lB5f8 throws (oOjUpbj5GyI needs console JPEG codec).
