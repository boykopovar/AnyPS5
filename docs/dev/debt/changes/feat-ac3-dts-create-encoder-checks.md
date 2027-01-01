# libSceAc3Enc

## change [sceAc3EncCreateEncoder]

- [sceAc3EncCreateEncoder](../../../core/libs/prx/libSceAc3Enc/Export.cpp) (libSceAc3Enc) - the AJMI context is initialized on the first valid create request. How firmware 13.42 initializes the context and what it does with initialization failures remain unread. The setup record, AJMI result mapping and instance handle follow [BunnyFl's disassembly](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738). AnyPS5's AJM instance exhaustion also maps to 0x80E0000A. Failed guest output copies return 0x80E00002 and release the instance. Console output pointer faults and setup results are unmeasured.

## change [The answers without an encoder]

- [AC-3 encode and delete](../../../core/libs/prx/libSceAc3Enc/Export.cpp) (libSceAc3Enc) - DeleteEncoder destroys the current AJMI instance, retries the privileged transient error and clears the handle. AnyPS5 returns the final destroy result. Firmware 13.42 was read through the handle reset. Encode, EncodeAsync and Flush reject an invalid handle and throw for a live handle. Only their handle argument is known. WaitEncode returns 0x80E00009 and IsEncoding returns 0 because no asynchronous encode is supported.

# libSceDtsEnc

## change [sceDtsEncCreateEncoder]

- [sceDtsEncCreateEncoder](../../../core/libs/prx/libSceDtsEnc/Export.cpp) (libSceDtsEnc) - enforces firmware 13.42's argument checks (`0x80FA0002` null, `0x80FA0003` channels, `0x80FA0004` rate, `0x80FA0006` mode, `0x80FA0007` reserved zero, `0x80FA0008` second create), then initializes the AJMI context, creates a codec 0xa instance, submits the 0x6001 setup job with the 0x10-byte record and maps AJMI retry and out-of-resources to 0x80FA000A; delete releases the instance and accepts only the live handle. The check chain and delete codes were measured on a PS5 Pro at firmware 13.60 ([reading](https://github.com/boykopovar/AnyPS5/issues/28574#issuecomment-8025950310)); the AJMI sequence and setup record follow the 13.42 disassembly. FFmpeg has a DTS encoder named `dca`, but it is experimental and the stock recipe leaves it out as it leaves out `ac3`, so every setup job reports a fatal codec error and the instance is released.

## add Unknown function info

- [sceDtsEncEncode, sceDtsEncEncodeAsync, sceDtsEncFlush, sceDtsEncIsEncoding and sceDtsEncWaitEncode](../../../core/libs/prx/libSceDtsEnc/Export.cpp) (libSceDtsEnc) - names and NIDs are present in the [PS5 3.20 export inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceDtsEnc.c), but no credible prototypes were found. The declarations have no parameters solely to resolve known imports; this is not an ABI claim and callers must not call them until signatures are verified. `sceDtsEncDeleteEncoder` takes the handle the 13.42 disassembly compares against the stored instance
