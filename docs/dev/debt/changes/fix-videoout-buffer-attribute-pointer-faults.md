# libSceVideoOut

## change [sceVideoOutAddBufferAttributeOption]

- [sceVideoOutAddBufferAttributeOption](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut, NID `MBlv8YWoyOk`) - the signature `(VideoOutBufferAttribute2*, uint64_t option)` comes from [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/60977b29103452b9681ae10c7a9011d44965bf16/src/SharpProspero/Interop/VideoOut/VideoOut.cs#L174-L176) and the call site in PPSA25380, which passes 0x20 and ignores the result. The option is ORed into `attribute->option`, as a PS5 (firmware 11.60, payload process) does: it ORed 0x20, 0x8, 0x1 and 0x8000000000000000 into the 64-bit option at offset 24 and changed no other byte; what it does with an option when a buffer is registered is unmeasured. A null attribute and the address 0x10 faulted there (SIGSEGV, two runs), as they do here. Option 0x20 makes `sceVideoOutRegisterBuffers2` throw, as every option other than 0 and 8; what it selects for an overlay buffer is unknown

## add Unknown function info

- [sceVideoOutSetBufferAttribute2, sceVideoOutSetBufferAttribute, sceVideoOutRemoveBufferAttributeOption](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut) - a null attribute and an attribute that cannot be read or written end in `GuestFault_nid_no_patch`: on a PS5 (firmware 11.60, payload process, two runs, prototypes assumed) null and the address 0x10 raised SIGSEGV. The first store or load that faulted was at offset 0x20 in `sceVideoOutSetBufferAttribute2` and 0x18 in the other two; how much of a partly mapped attribute is written before the fault is not measured
