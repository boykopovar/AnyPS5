# libSceSystemService

## change [sceSystemServiceLaunchApp]

- [sceSystemServiceLaunchApp](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - AnyPS5 runs one title and starts no other: a 9-character title ID returns 0x8094000f, as a homebrew title got on a PS5 ([RetroArch's forwarder tile](https://github.com/mihawk-99/PS5_RetroArch/blob/d5e2fd2868e44c1dbfdc2eb0f2c05443e6850d6d/forwarder/tile.c#L6-L8)). That source does not give the arguments of its call, so the answer for a null `argv` or launch context, which Prospero Explorer (PPSA99109) and Prospero Multi Tools (PPSA99110) pass, and for the running title's own ID is not measured. A null, unreadable or other-length title ID throws, as its answer is unknown. The signature follows [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/SystemService/SystemService.cs#L141-L148)

# libSceAppInstUtil

## change [sceAppInstUtilInitialize, sceAppInstUtilTerminate, sceAppInstUtilAppExists]

- [sceAppInstUtilInitialize, sceAppInstUtilTerminate, sceAppInstUtilAppExists](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) (libSceAppInstUtil) - `sceAppInstUtilAppExists` writes 1 only for the running title's id, as another title cannot be launched (`sceSystemServiceLaunchApp` refuses). The meanings follow [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/AppInstUtil/AppInstUtil.cs#L18-L88). The results follow firmware 13.42 `libSceAppInstUtil.sprx` (read from disassembly, not measured on a console): initialization is counted and both calls always return 0, and `sceAppInstUtilAppExists` answers 0x80A30003 for a null pointer, then 0x80A31000 while the count is not positive. The console's service may still fail to connect after a successful initialization; that path isn't modelled. The non-zero value a console writes for an installed title is unmeasured
