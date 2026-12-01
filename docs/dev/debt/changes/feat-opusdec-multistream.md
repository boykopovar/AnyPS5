# libSceOpusDec

## remove [Later callable exports]

## remove `ewfq1d5iJhU`

## change [sceOpusDecCancel, sceOpusDecCreate, `-NcPFjTj5zU`

- [sceOpusDecCancel, sceOpusDecCreate and the sceOpusMultistreamDec Create, CreateEx, six Decode, Destroy, Ctl and Cancel exports](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - throw after the argument checks firmware 13.42's module makes before it tests the decoder state's magic at offset 0x88; that test and what follows are not reproduced. Read from disassembly and run under a CPU emulator, not measured on a console. Parameter lists come from register use; the multistream parameter names follow libopus's `opus_multistream_decoder_create`, not the module. Both create calls check a channel mapping after these checks, but which argument holds it is not established (only rcx of Create and r8 of CreateEx are unread), so no multistream decoder is created and the other calls have no state to act on. Closes when: the mapping argument and its error codes are read from the module.

## change [sceOpusDecGetAjmContext, `gMazl3u8Y40`

- [sceOpusDecGetAjmContext, sceOpusMultistreamDecGetAjmContext, sceOpusMultistreamDecInitialize and sceOpusMultistreamDecGetSize](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - only the cases firmware 13.42's module settles without a decoder are answered; parameter lists come from register use. The two GetAjmContext calls return `0x81740000` for a null state and 0 for a null output; for a real state the module reads its state layout (offsets 0x88 and 0x90), which the host does not keep, so they throw. `sceOpusMultistreamDecInitialize` returns `0x8174000d` for a null context; otherwise the module initializes AJM into that context and registers the decoder module as `sceOpusDecInitialize` does, so it shares that context table; that the two APIs' contexts are interchangeable is inferred, not read. `sceOpusMultistreamDecGetSize` is complete: three 32-bit values checked against 1 to 12 and a sum below 13, returning 0x290. Read from disassembly, not measured on a console.

## add Unknown function info

- [sceOpusMultistreamDecTerminate](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - listed as a function export of the [13.60-labelled image](https://github.com/xdCloudy/PS5-13.60-Function-Stub-Library/blob/ba1933f305f1934ed2a12c94479a977844bdbe5a/data/firmware-13.60/libsceopusdec-69c895457e.jsonl) only, not of its 3.20 reference, and no argument checks were read for it; NID `ewfq1d5iJhU` is the SHA-1 of this name, but its parameter list and behaviour were not read, so the parameterless declaration only resolves the import and throws.

## add Functional

- [sceOpusMultistreamDecInitialize](../../../core/libs/prx/libSceOpusDec/include/OpusDecoder.hpp) (libSceOpusDec) - shares `sceOpusDecInitialize`'s host-safety fallback: it returns `0x8174000d` when `context` is unwritable via `GuestCopyOut_nid_no_patch`; console behavior unmeasured.
