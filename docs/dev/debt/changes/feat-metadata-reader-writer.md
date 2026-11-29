# libSceMetadataReaderWriter

## add Functional

- [Metadata, ParserInterface and Value layouts](../../../core/libs/prx/libSceMetadataReaderWriter/Export.cpp) - nothing here is measured on a console or a title: the field-container pointer at 0x28, the count at container+4, `getFieldCount`'s result type, the `Value` offsets and the copy lengths are inferred from the 11.00 and 13.40 module bodies only. Unverified: whether 13.40 copies `0x38` bytes unconditionally or has a version or size guard, so following it reads and writes eight bytes past an `0x30`-byte 11.00 object. An invalid guest pointer throws `invalid_argument` where the console faults, and the 13.40 log an invalid `Value` type produces is not reproduced.
- [Metadata::getFieldCount, ParserInterface copies and Value::operator=](../../../core/libs/prx/libSceMetadataReaderWriter/Export.cpp) - implementation from the 11.00 and 13.40 bodies: `getFieldCount` answers 0 for a null container, otherwise the 32-bit count at container+4; the two `ParserInterface` constructors copy 13.40's `0x38` bytes; `Value::operator=` copies the 4-byte type and the qword at +8, and the qword at +0x10 only for types 0..3, leaving +0x10, the padding at +4 and the return value as both modules do.

## change [_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv, _ZNK23sceMetadataReaderWriter8Metadata8getFieldEiRSsRNS_5ValueE, _ZNK23sceMetadataReaderWriter8Metadata8getValueERKSsRNS_5ValueE, _ZNK23sceMetadataReaderWriter8Metadata9dumpValueEv]

- [getField, getValue and dumpValue](../../../core/libs/prx/libSceMetadataReaderWriter/Export.cpp) - names and NIDs match the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceMetadataReaderWriter.c); these three still throw through `NotImplemented_nid_no_patch`; their signatures and behavior are unverified.

## change [_ZN23sceMetadataReaderWriter13writeMetadataERKSsRKNS_8MetadataEjPS2_, _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_, _ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_, _ZN23sceMetadataReaderWriter16extractThumbnailERKSsjRNS_9ThumbnailE, _ZN23sceMetadataReaderWriter16getNumOfMimeTypeERKSsPi]

- [writeMetadata with the extra Metadata argument, extractThumbnail and getNumOfMimeType](../../../core/libs/prx/libSceMetadataReaderWriter/Export.cpp) - names and NIDs match the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceMetadataReaderWriter.c); these three still throw through `NotImplemented_nid_no_patch`; their signatures and behavior are unverified.

## change [_ZN23sceMetadataReaderWriter17getParserInfoListERSt6vectorINS_10ParserInfoESaIS1_EE, _ZN23sceMetadataReaderWriter18registerParserInfoERKSt6vectorINS_10ParserInfoESaIS1_EE, _ZN23sceMetadataReaderWriter20unregisterParserInfoEv, _ZN23sceMetadataReaderWriter23registerParserInterfaceEjRKNS_15ParserInterfaceE, _ZN23sceMetadataReaderWriter5ValueaSERS0_]

- [getParserInfoList, registerParserInfo, unregisterParserInfo and registerParserInterface](../../../core/libs/prx/libSceMetadataReaderWriter/Export.cpp) - names and NIDs match the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceMetadataReaderWriter.c); these four still throw through `NotImplemented_nid_no_patch`; their signatures and behavior are unverified.
