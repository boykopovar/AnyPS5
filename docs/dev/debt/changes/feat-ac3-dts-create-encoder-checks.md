# libSceAc3Enc

## change [sceAc3EncCreateEncoder]

- [sceAc3EncCreateEncoder](../../../core/libs/prx/libSceAc3Enc/Export.cpp) (libSceAc3Enc) - the AJMI context is initialized on the first valid create request. How firmware 13.42 initializes the context and what it does with initialization failures remain unread. The setup record, AJMI result mapping and instance handle follow [BunnyFl's disassembly](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738). AnyPS5's AJM instance exhaustion also maps to 0x80E0000A. Failed guest output copies return 0x80E00002 and release the instance. Console output pointer faults and setup results are unmeasured.

## change [The answers without an encoder]

- [AC-3 encode and delete](../../../core/libs/prx/libSceAc3Enc/Export.cpp) (libSceAc3Enc) - DeleteEncoder destroys the current AJMI instance, retries the privileged transient error and clears the handle. AnyPS5 returns the final destroy result. Firmware 13.42 was read through the handle reset. Encode, EncodeAsync and Flush reject an invalid handle and throw for a live handle. Only their handle argument is known. WaitEncode returns 0x80E00009 and IsEncoding returns 0 because no asynchronous encode is supported.

# libSceDtsEnc

## change [sceDtsEncCreateEncoder]

- [sceDtsEncCreateEncoder](../../../core/libs/prx/libSceDtsEnc/Export.cpp) (libSceDtsEnc) - `int32_t (int32_t* handle, const void* p, int32_t* status)` makes firmware 13.42's argument checks ([reading](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738), disassembly only, not run on a console) and throws past them, since nothing here encodes: `0x80FA0002` for a null `handle` or `p`, then `0x80FA0003` unless the 32-bit `p+0x04` (channels) is 6, `0x80FA0004` unless `p+0x08` (rate) is 48000, `0x80FA0006` unless `p+0x0c` (mode) is 0 or 1, and `0x80FA0007` unless `p+0x10` is 0. The console's first check, `0x80FA0008` while an encoder exists, fires on the second create. The check chain and the delete codes were measured on a PS5 Pro at firmware 13.60 ([reading](https://github.com/boykopovar/AnyPS5/issues/28574#issuecomment-8025950310)); the AJMI setup and the instance lifecycle after the checks follow the same disassembly. Create initializes the AJMI context on the first valid request, creates a codec 0xa instance with flags 0x31 or 0x131, submits the 0x6001 setup job with the 0x10-byte record and maps AJMI retry and out-of-resources to 0x80FA000A; delete releases the instance and accepts only the live handle. FFmpeg has no DTS encoder, so every setup job reports a fatal codec error and the instance is released.

## add Unknown function info

- [sceDtsEncEncode, sceDtsEncEncodeAsync, sceDtsEncFlush, sceDtsEncIsEncoding and sceDtsEncWaitEncode](../../../core/libs/prx/libSceDtsEnc/Export.cpp) (libSceDtsEnc) - names and NIDs are present in the [PS5 3.20 export inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceDtsEnc.c), but no credible prototypes were found. The declarations have no parameters solely to resolve known imports; this is not an ABI claim and callers must not call them until signatures are verified. `sceDtsEncDeleteEncoder` takes the handle the 13.42 disassembly compares against the stored instance
