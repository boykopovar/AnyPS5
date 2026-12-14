# libSceOpusDec

## remove [Later callable exports]

## remove `ewfq1d5iJhU`

## change [sceOpusDecCancel, sceOpusDecCreate, `-NcPFjTj5zU`

- [sceOpusDecCancel and the sceOpusMultistreamDec Create, CreateEx, six Decode, Destroy, Ctl and Cancel exports](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - `sceOpusDecCancel` throws after the argument checks firmware 13.42's module makes before its magic check at offset 0x88; later behavior is not reproduced (read from disassembly/CPU emulator, not hardware; multistream parameter names follow libopus). Both create calls check channel mapping after these checks, using an unverified argument (`Create` `rcx` / `CreateEx` `r8` unread); the host skips that mapping check and supplies `{0,1}` for mono and coupled stereo, while >2 channels, uncoupled stereo, finite timeouts and `main`-created state (no magic) throw. A 13.60 payload confirmed argument errors on `DecodeFloat`, `DecodeWithPriorityAndTimeout`, `DecodeFloatWithPriorityAndTimeout` and `Ctl`, returning `0x81740001` on zeroed state. Closes when: magic handling and mapping/error codes are established.

## change [sceOpusDecGetAjmContext, `gMazl3u8Y40`

- [sceOpusMultistreamDecInitialize and sceOpusMultistreamDecGetSize](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - `sceOpusMultistreamDecInitialize` returns `0x8174000d` for a null context. The host writes a registry context ID and `sceOpusMultistreamDecTerminate` releases it. The [firmware 13.42 initialization at 0x1040](https://github.com/boykopovar/AnyPS5/pull/19122) instead initializes AJM and registers codec 24. Whether either Terminate releases that context is unknown. `sceOpusMultistreamDecGetSize` requires channels and streams from 1 to 12, coupled streams from 0 to streams, and streams plus coupled streams at most 12. It returns 0x290. A PS5 Pro payload process (13.60) confirmed the argument answers, including the `sceOpusMultistreamDecGetSize` matrix of `0x290` and the `0x81740003`/`0x81740016`/`0x81740017` refusals.

## add Unknown function info

- [sceOpusMultistreamDecTerminate](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - listed as a function export of the [13.60-labelled image](https://github.com/xdCloudy/PS5-13.60-Function-Stub-Library/blob/ba1933f305f1934ed2a12c94479a977844bdbe5a/data/firmware-13.60/libsceopusdec-69c895457e.jsonl) only, not of its 3.20 reference, and no argument checks were read for it; NID `ewfq1d5iJhU` is computed from this name. The host declaration takes the context pointer inferred from `sceOpusDecTerminate` and the registry; no console or firmware observation establishes which argument it reads or what state it releases, and the console's AJM context release is unreproduced.
