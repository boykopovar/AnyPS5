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

# libSceHmd2

## change [libSceHmd2 reprojection session]

- the [libSceHmd2 reprojection session](../../../core/libs/prx/libSceHmd2/Export.cpp) follows [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/main/src/libs/libHmd2.cpp)'s state machine with the layouts its static_asserts pin: `sceHmd2ReprojectionQueryBufferSizeAlign` answers the 0x100828-byte, 0x100-aligned requirement a retail PS5's firmware 13.60 reports for every argument while the process's positional setting is unset (measured in this pull request's discussion; KytyPS5's 16-byte state is not what the console answers) and, after `sceHmd2ReprojectionSetAllowPositionalReprojection` records a first argument of n = 1 to 5, the 0x1103000 + n * 0x1000000-byte, 0x1000-aligned requirement a retail PS5's firmware 13.40 answers instead, `sceHmd2ReprojectionSetAllowPositionalReprojection` answering 0 for a first argument of 0 to 5, recording it process-wide without an initialization and answering `PARAMETER_INVALID` (0x8A720009) for 6, 7, 8, 0xFF and 0xFFFFFFFF with the previous setting kept, the console ignoring the setting call's further parameters and the query's own arguments (the restored ABI carries the single mode argument) (measured on a retail PS5's firmware 13.40 in this pull request's discussion, where PPSA23479 and PPSA05666 set 2 before their query and PPSA01317 leaves the setting unset; every measurement was taken without a reprojection session, so what the setting call returns inside a session and whether the query still follows the setting there is not measured - PPSA01317's in-session queries only exercised the unset setting), and the 16-byte, 8-aligned state (output mode, timing in microseconds) the session keeps occupies the start of the 0x100828 buffer, `sceHmd2ReprojectionInitialize` first reads the process's app info on the firmware and answers 0x8A72001F before its arguments when `sceKernelGetAppInfo` fails or the info's nonzero attribute field lacks bit 0x400 (the answer MLB The Show 25 gets on #8645; module read, firmware 13.40); the emulator's app info does not model the attribute fields, so every caller passes the gate. It answers `PARAMETER_NULL` (0x8A720008) for a null param or buffer, throws for an auxiliary-memory buffer (the host has no camera), writes the state into the guest's work buffer through checked guest copies with the timing the param carries or the 3000 us default and answers 0, and a second initialization answers `REPROJECTION_ALREADY_INITIALIZED` (0x8A72000C). There is no reprojection stage on the host, so the session is bookkeeping only. `sceHmd2ReprojectionSetTiming` answers reprojection `NOT_INITIALIZED` (0x8A72000B) without a session, `PARAMETER_INVALID` (0x8A720009) below 2000 us and above 7000 us (measured, firmware 13.40 module read; the previous release threw there) and otherwise records the value rounded up to the next hundred microseconds in the work buffer through checked guest copies, answering 0 at once when the rounded value equals the current timing; the module forwards `sceVideoOutSetDisplayEventPosition`'s result when the timing changes, which is not modelled until VideoOut grows that export. `sceHmd2ReprojectionEnableVrMode` answers reprojection `NOT_INITIALIZED` without a session, `VIDEO_OUT_ERROR_INVALID_VALUE` (0x80290001) for an output mode other than KytyPS5's 89/91 Hz (0x2000C) and 119/88 Hz (0x2000F), and otherwise `VIDEO_OUT_ERROR_NO_DEVICE` (0x80290018, [KytyPS5 errno.h](https://github.com/KytyPS5/KytyPS5/blob/main/src/libs/errno.h)): the console reports no VR runtime, so the state's output mode stays 0. `sceHmd2ReprojectionTerminate` ends the session: it clears the record under the reprojection mutex and answers 0, so afterwards the gated exports answer `NOT_INITIALIZED` again and a new initialization is accepted; this teardown follows the session model, it is not a console measurement, and the positional setting survives it, as it survives a second initialization. The record is a borrow of the guest's work buffer: the guest keeps the buffer for the session's lifetime and frees it after terminating, every read and write of the record happens inside an export call under the mutex through checked guest copies, and no export frees guest memory. An unreadable or unwritable work buffer returns `PARAMETER_NULL` (0x8A720008) and preserves `errno`; console behavior on inaccessible work memory is unmeasured. A guest that frees the buffer while the session is live breaks that contract, and the writes still land in the guest address space at the address the guest gave, where the guest's own allocator owns the memory again, so the guest corrupts its own heap exactly as it would on hardware

# libSceAudioPropagation

## add Functional

- [sceAudioPropagationSystemDestroy, sceAudioPropagationSystemQueryInfo, sceAudioPropagationSystemSetAttributes, sceAudioPropagationSystemGetRays, sceAudioPropagationSourceCreate, sceAudioPropagationSourceSetAttributes, sceAudioPropagationSourceRender and sceAudioPropagationSourceSetAudioPath](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - system state stored at the CPU memory address is read through checked guest copies, and clearing its magic on destroy uses a checked guest copy; unreadable system memory answers `0x8A700002` while an unwritable state on destroy returns `0x8A700003` and preserves `errno` with the system kept. Console behavior on inaccessible system memory is unmeasured.

# libSceHidControl

## add Functional

- [sceHidControlPswUpdateGetDeviceFirmwareUpdateTelemetryData](../../../core/libs/prx/libSceHidControl/Export.cpp) (libSceHidControl) - writing the 0x40-byte telemetry record through `GuestCopyOut_nid_no_patch` and returning `0x803b3001` with `errno` preserved for an unwritable output is a host-safety fallback; console behavior on inaccessible memory is unmeasured. The ioctl still runs before the output copy.

# libSceVideoOut

## add Functional

- [sceVideoOutConfigureOutputMode_](../../../core/libs/prx/libSceVideoOut/InventoryExports.cpp) (libSceVideoOut) - copying the 0x20-byte mode record through `GuestBytes::CopyIn` and returning `VIDEO_OUT_ERROR_INVALID_ADDRESS` with `errno` preserved for an unreadable record is a host-safety fallback; console behavior on inaccessible memory is unmeasured.

# libSceIpmi

## add Functional

- [_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv](../../../core/libs/prx/libSceIpmi/PendingExports.cpp) (libSceIpmi) - reading the two 64-bit configuration fields through `GuestCopyIn_nid_no_patch` and raising a guest fault for a null or unreadable record is a host-safety fallback that preserves `errno`; console behavior on inaccessible memory is unmeasured.

# libSceNgs2.native

## add Functional

- [sceNgs2ParseWaveformData](../../../core/libs/prx/libSceNgs2.native/src/Atrac9.cpp) (libSceNgs2.native) - reading the guest waveform bytes through bounded `GuestCopyIn_nid_no_patch` chunks and returning `SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA` with `errno` preserved for an unreadable input is a host-safety fallback; console behavior on inaccessible waveform memory is unmeasured.
