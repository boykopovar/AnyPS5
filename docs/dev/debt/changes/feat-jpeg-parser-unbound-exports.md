# libSceJpegParser

## add Unknown function info

- [947b0wgy+oo, EU-X+AriMlg and mQgXX9lB5f8](../../../core/libs/prx/libSceJpegParser/Thumbnail.cpp) (libSceJpegParser) - 13.42 exports from #21873 (parts 6, [8](https://github.com/boykopovar/AnyPS5/issues/21873#issuecomment-6962328618), 10; disassembly, not console). EU-X+AriMlg returns 0x809D4054. 947b0wgy+oo ([WriteMetadata.cpp](../../../core/libs/prx/libSceJpegParser/WriteMetadata.cpp)) rewrites one existing Exif APP1: non-Exif (ImageUtil), multiple Exif APP1, MPF, mixed nonzero getters, chained IFDs, tags outside the ordinary TIFF/EXIF allowlist, copied payloads over APP1 limit, unsupported MakerNotes, malformed directories, and APP1 over 65535 bytes throw. Empty title writes count 2; empty MakerNote omits frames (count 0 if none left); title-only adds one zero byte (multiple trailing zeros accepted on re-parse). File-mode, revalidation, and Cronos behavior are unverified. mQgXX9lB5f8 throws (oOjUpbj5GyI needs console JPEG codec).
