# libSceXml

## add Functional

- [Writable node ids](../../../core/libs/prx/libSceXml/src/WritableTree.cpp) (libSceXml) - the console representation of a writable node position and its behaviour after deletion are unmeasured. The host uses an opaque, nonzero position unique within the document generation. Detaching preserves it and deletion invalidates it even if a later node occupies the same host address.

- [Document::insertNode, Document::removeChild and Node::removeChild](../../../core/libs/prx/libSceXml/src/WritableTree.cpp) (libSceXml) - the result for an attribute supplied as the reference child or the child to remove is unmeasured. The host leaves both lists intact and reports `0x80850201`, as for other nodes outside the child list.

- [AttributeList and Attr string inputs](../../../core/libs/prx/libSceXml/src/AttributeList.cpp) and [Document::getElementsByTagName](../../../core/libs/prx/libSceXml/src/Document.cpp) (libSceXml) - guest faults for unreadable non-null buffers follow the existing 13.42 fault descriptions, unverified on console. They cover either string in `addAttribute`, the name in `getAttribute` and `getElementsByTagName`, and the input to `setName` and `setValue`. An unreadable string descriptor throws a logic error. The module's handling of that input is unknown.

- [DocumentBuilder::parse](../../../core/libs/prx/libSceXml/src/DocumentBuilder.cpp) and [Sax::Parser::parse](../../../core/libs/prx/libSceXml/src/SaxParser.cpp) (libSceXml) - unreadable non-null string descriptors and input buffers are unmeasured. The host throws without consuming the chunk. SAX snapshots each chunk before dispatching its events. A callback changing the original input cannot change the remaining events from that chunk.

- [Initializer::initialize callback exceptions](../../../core/libs/prx/libSceXml/Export.cpp) (libSceXml) - recovery from an allocator exception is unmeasured on console. A throwing wrapper or engine allocation clears the handle and releases the blocks already acquired. A deallocator that throws during cleanup can still leave blocks allocated.

- [MemAllocator deleting destructor and Document::serialize](../../../core/libs/prx/libSceXml/Export.cpp) (libSceXml) - guest faults follow module observations, unverified on console. The abstract base deleting destructor issues `ud2` on every call in 13.60, including through the base vtable. In 13.40 serialization faults on an unreadable first byte of a non-null parameter or an unwritable non-null result.

- [DocumentBuilder::initialize allocation failures](../../../core/libs/prx/libSceXml/src/DocumentBuilder.cpp) (libSceXml) - firmware 13.42 faults when allocation 2 or 9 returns null. Both raise a guest fault after releasing earlier blocks. The host also rolls back earlier blocks if an allocator throws. Recovery from callback exceptions is unmeasured.

- [SAX parser allocation failures](../../../core/libs/prx/libSceXml/src/SaxParser.cpp) (libSceXml) - recovery after allocation or callback exceptions is unmeasured. The host releases earlier initialization blocks and temporary attribute lists on exceptions. If replacing the handler fails after freeing its adapter, parsing reports a missing handler until another is installed. Firmware 13.42 leaves a dangling adapter on this allocation failure.

# libSceNpCommon

## add Functional

- [sceNpBase64GetDecodeSize, sceNpBase64Decoder, sceNpBase64Encoder, sceNpBase64UrlGetDecodeSize, sceNpBase64UrlDecoder, sceNpBase64UrlEncoder, sceNpUtilNumChars and sceNpXmlParseInit](../../../core/libs/prx/libSceNpCommon/Strings.cpp) (libSceNpCommon) - the console behavior for unreadable or unwritable guest pointers is unmeasured. As a host-safety fallback the Base64 calls read their source and write their result through checked guest copies, returning `0x80558009` and leaving the caller's `errno` unchanged on failure. `sceNpUtilNumChars` reads the string through a checked copy and returns `0x80550601` on failure; `sceNpXmlParseInit` builds the 0x260-byte context locally, copies it out once, and returns `0x80550601` if unwritable.

- [sceNpStrToInt32, sceNpStrToInt64, sceNpStrToUInt32 and sceNpStrToUInt64](../../../core/libs/prx/libSceNpCommon/Strings.cpp) (libSceNpCommon) - returning `0x80558009` for a null or unreadable source string is a host-safety fallback that preserves `errno` and leaves the value and parsed-length outputs unchanged; console behavior on those pointers is unmeasured. The source string is copied before parsing.

- [sce::np::RingBufMemory::Expand](../../../core/libs/prx/libSceNpCommon/RingBuf.cpp) (libSceNpCommon) - expanding a memory ring buffer with no storage throws `std::invalid_argument` on the host, and an unwritable object throws before the storage is reallocated; the module behavior on those invalid states was not measured. The allocator is not called in either case.

- [sceNpServerErrorJsonGetErrorCode and sceNpServerErrorJsonMultiGetErrorCode](../../../core/libs/prx/libSceNpCommon/Json.cpp) (libSceNpCommon) - returning the HTTP status error for a null, unreadable or over-2 GiB JSON body and preserving `errno` is a host-safety fallback; console behavior on those pointers is unmeasured. The body is copied before parsing.

# libSceVrTracker2

## add Functional

- [sceVrTracker2Initialize](../../../core/libs/prx/libSceVrTracker2/Export.cpp) (libSceVrTracker2) - tracker-mode work memory is cleared through checked guest copies; an unreadable or unwritable buffer returns `0x8A740006`, preserves `errno` and leaves the module uninitialized. Console behavior on inaccessible work memory is unmeasured.

# libSceFaceTracker

## add Functional

- [sceFaceTrackerRegisterUser, sceFaceTrackerUnregisterUser, sceFaceTrackerGetUserFeature, sceFaceTrackerGetUserIdByTrackId and sceFaceTrackerGetTrackIdByUserId](../../../core/libs/prx/libSceFaceTracker/Export.cpp) (libSceFaceTracker) - context fields and the user and track arrays are read and written through checked guest copies; an unreadable or unwritable field returns `0x812a0001` and preserves `errno`. Console behavior on inaccessible memory is unmeasured.
