# libScePngParser

## change [Callable exports]

- [Callable exports](../../../core/libs/prx/libScePngParser/Export.cpp) - Seven 3.20 callable NIDs are import-resolution declarations. Five are the `sceMetadataReaderWriter::pngParser` functions whose mangled names hash to them: `suBT1aYALqA` is `pngParserFinalize`, `zfzpwUnVvYE` `pngParserInitialize`, `70kLUNq+dvQ` `pngParserReadMetadata`, `I58FzHBd1OE` `pngParserWriteMetadata` and `Ena5vQ+C5Vs` `pngParserExtractThumbnail`; `G6G-KRVQEwI` and `ji+m7tJEFUk` stay literal NID aliases. Return types and the `Metadata` and `Thumbnail` layouts remain unverified; the wrappers read and write `Metadata` through the virtual methods the existing implementations use. `pngParserReadMetadata` and `pngParserWriteMetadata` forward to `MBQfjtzRyh0` and `pLHjV7MzAKI`; their 3.20 return values are not measured on a console. `pngParserInitialize` and `pngParserExtractThumbnail` still throw. Data exports require separate layout and ownership analysis.

## add Functional

- [pngParserReadMetadata and pngParserWriteMetadata](../../../core/libs/prx/libScePngParser/Export.cpp) (libScePngParser) - the 3.20 wrappers take a guest `std::string` path and `Metadata` objects through the same `GuestString` and virtual accessors as `MBQfjtzRyh0` and `pLHjV7MzAKI`; a null path, request or output, an unreadable guest object, a missing configured allocator and an unwritable output throw as those implementations do. Their exact 3.20 return values are not measured on a console.
