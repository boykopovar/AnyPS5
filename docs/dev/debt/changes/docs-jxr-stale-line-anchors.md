# libSceJxr

## change [PKImageDecode_Copy]

- [PKImageDecode_Copy](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: the pinned jxrlib abstract method [`JXRGlue.c`](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.c#L865-L878) ignores every argument and returns `WMP_errAbstractMethod` (-3), defined in [`windowsmediaphoto.h`](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L224); `ERR` is a 64-bit `long` on the target LP64 ABI ([same header](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L243)).

## change [PKImageEncode_SetGPSInfoMetadata_WMP]

- [PKImageEncode_SetGPSInfoMetadata_WMP](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: LP64 layout/ABI and heap pairing are inferred. Header-done returns -109 unchanged; otherwise free/clear/allocate/copy GPS bytes. Allocation failure leaves null/0; nonzero null input throws after allocation. Sources: [wrapper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1119-L1123), [helper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1011-L1033), [record](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.h#L380-L438), [codes/ERR](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L226-L243).

## change [PKImageEncode_SetIPTCNAAMetadata_WMP]

- [PKImageEncode_SetIPTCNAAMetadata_WMP](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: LP64 layout/ABI and heap pairing are inferred. Header-done returns -109 unchanged; otherwise free/clear/allocate/copy IPTC NAA bytes. Allocation failure leaves null/0; nonzero null input throws after allocation. Sources: [wrapper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1127-L1131), [helper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1011-L1033), [record](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.h#L380-L438), [codes/ERR](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L226-L243).

## change [PKImageEncode_SetPhotoshopMetadata_WMP]

- [PKImageEncode_SetPhotoshopMetadata_WMP](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: LP64 layout/ABI and heap pairing are inferred. Header-done returns -109 unchanged; otherwise free/clear/allocate/copy Photoshop bytes. Allocation failure leaves null/0; nonzero null input throws after allocation. Sources: [wrapper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1135-L1139), [helper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1011-L1033), [record](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.h#L380-L438), [codes/ERR](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L226-L243).

## change [PKImageEncode_SetXMPMetadata_WMP]

- [PKImageEncode_SetXMPMetadata_WMP](../../../core/libs/prx/libSceJxr/Export.cpp): PS5 behavior and ABI are unverified. Follows pinned [JXRGlueJxr.c](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1046-L1106): replaces the first dc:format, copies the original tail and uses the first-NUL length. Header-done failure clears the stored count without freeing its pointer. Other paths free prior metadata, allocate a temporary through PKAlloc and retain source errors. U32 count arithmetic wraps before size_t promotion. Null encoder/nonempty null input and the UINT32_MAX copy into its wrapped allocation throw; allocation failure still takes precedence. Closes when the console implementation and ABI are measured.

## change [PKImageEncode_SetEXIFMetadata_WMP]

- [PKImageEncode_SetEXIFMetadata_WMP](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: LP64 encoder layout, ABI and guest heap pairing are inferred. Header-done returns -109 unchanged; otherwise free old bytes, clear count, allocate/copy and save count. Allocation failure leaves null/0; nonzero null input throws after successful allocation. Sources: [wrapper/helper](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlueJxr.c#L1011-L1115), [record](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.h#L380-L438), [codes/ERR](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/windowsmediaphoto.h#L226-L243).

## change [termPostProc]

- [termPostProc](../../../core/libs/prx/libSceJxr/Export.cpp): not measured on a PS5: the guest ABI and 88-byte record layout are inferred from pinned [postprocess.c](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/decode/postprocess.c#L87-L98) and [strcodec.h](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/strcodec.h#L312-L317). For each channel it frees each non-null slot at `slot - 1` through the guest heap and leaves slot values unchanged; zero channels access nothing. A null table with positive channels throws where upstream dereferences it.

## change [attachISWrite]

- [attachISWrite](../../../core/libs/prx/libSceJxr/src/BitIo.cpp) not measured on a PS5: LP64 prototypes/layouts are inferred from export names; invalid pointers and callback executability remain unverified. Null state/stream/callback throws. Calls GetPos with the original offset field, ignores its result, then initializes the writer with the preceding 8192-byte buffer, preserving shadow and offset. Source: [algorithm](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/strcodec.c#L1142-L1155), [layout](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/strcodec.h#L165-L188), [packet size](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/ansi.h#L33).

## change [initPostProc]

- [initPostProc](../../../core/libs/prx/libSceJxr/Export.cpp) not measured on a PS5: ABI/layout and guest allocator pairing are inferred. Null tables with channels or overflowing allocation arithmetic throw. Two allocations per channel are offset by one record; boundary textures become 3, the right boundary copies the left, interior bytes stay untouched. Source overflow/failure returns -1 with prior allocations retained; zero channels succeeds. Sources: [algorithm](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/decode/postprocess.c#L53-L85), [record](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/strcodec.h#L312-L317), [prototype](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/image/sys/strcodec.h#L550).
