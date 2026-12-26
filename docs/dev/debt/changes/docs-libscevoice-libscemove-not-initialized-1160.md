# libSceVoice

## change [sceVoicePausePortAll, sceVoiceResumePortAll]

- [sceVoicePausePortAll, sceVoiceResumePortAll](../../../core/libs/prx/libSceVoice/Export.cpp) (libSceVoice) - both return 0x804E0801 while the library is not initialized, as a PS5 does (firmware 11.60, payload process, one run), and 0 otherwise, which is not measured and follows [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/c1b26558352b863f80142256e4df38585aa7d727/src/core/libraries/voice/voice.cpp#L356-L437); the PS3 calls in [RPCS3](https://github.com/RPCS3/rpcs3/blob/be69c054eeac57e2e671697a463473d37fe5a7b2/rpcs3/Emu/Cell/Modules/cellVoice.cpp#L462-L543) make the same check. Like `sceVoicePausePort` they change nothing that is reported: [VitaSDK](https://github.com/vitasdk/vita-headers/blob/ae5808f3105c42fa3373ba4ab64ab54e2e3ca848/include/psp2/voice.h#L540-L557) documents that pausing every port keeps the buffered data and the reported state, and nothing here processes port data

## change [sceVoiceSetMuteFlagAll, sceVoiceSetBitRate, sceVoiceUpdatePort]

- [sceVoiceSetMuteFlagAll, sceVoiceSetBitRate, sceVoiceUpdatePort](../../../core/libs/prx/libSceVoice/Export.cpp) (libSceVoice) - signatures follow [Orbital](https://github.com/AlexAltea/orbital/blob/master/tools/ida/db_types.json), behaviour the Vita's [VitaSDK](https://github.com/vitasdk/vita-headers/blob/ae5808f3105c42fa3373ba4ab64ab54e2e3ca848/include/psp2/voice.h#L250-L557). They return the not-initialized, port-range and missing-port codes the other port calls return. A PS5 (firmware 11.60, payload process, one run) returned the first, `0x804E0801`, for all three; the rest is not measured. The mute-all flag makes `sceVoiceGetMuteFlag` report every port muted without changing port flags. A non-voice port, a bitrate `sceVoiceCreatePort` rejects, a null param or a different port type throw, since the console's codes for them are unknown

# libSceVoiceQoS

## change [sceVoiceQoSEnableChat, sceVoiceQoSDisableChat and sceVoiceQoSInitHQ]

- [sceVoiceQoSEnableChat, sceVoiceQoSDisableChat and sceVoiceQoSInitHQ](../../../core/libs/prx/libSceVoiceQoS/Export.cpp): zero-argument chat wrappers validate initialization and throw because the chat backend is unimplemented; sceVoiceQoSInitHQ forwards directly to sceVoiceQoSInit. A PS5 (firmware 11.60, payload process, one run) returned the same `0x804E0901` for both chat calls before initialization. The sceVoiceQoSInitHQ forwarding is not measured on a console and mirrors the libSceVoice behaviour.
