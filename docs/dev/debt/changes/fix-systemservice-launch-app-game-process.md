# libSceSystemService

## change [sceSystemServiceLaunchApp]

- [sceSystemServiceLaunchApp](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - AnyPS5 runs one title and starts no other: another readable 9-character title ID returns 0x8094000f, as a homebrew title got on a PS5 ([RetroArch's forwarder tile](https://github.com/mihawk-99/PS5_RetroArch/blob/d5e2fd2868e44c1dbfdc2eb0f2c05443e6850d6d/forwarder/tile.c#L6-L8)). Null `argv` and a null launch context, which Prospero Explorer (PPSA99109) and Prospero Multi Tools (PPSA99110) pass, are accepted; the argument vector and the 0x20-byte launch context are read through checked guest copies with `errno` preserved. The signature follows [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/SystemService/SystemService.cs#L141-L148)

## add Unknown function info

- [sceSystemServiceLaunchApp guest arguments](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - the console's answers for the running title's own ID, a launch context whose first word is not 0x20, an argument string over 0x1000 bytes with its terminator, and an unreadable title ID, `argv` or launch context are unmeasured, so they throw. The 0x1000-byte argument limit follows firmware 13.60's `sceLncUtilLaunchApp` check, and the context size follows the [LncAppParam](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/06fcf7fd108fa080035cdd3259ed22eb07e0508c/include/orbis/_types/sys_service.h) layout that [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Platform/AppLauncher.cs) sets; its other fields are not read

# libSceAppInstUtil

## change [sceAppInstUtilInitialize, sceAppInstUtilTerminate, sceAppInstUtilAppExists]

- [sceAppInstUtilInitialize, sceAppInstUtilTerminate, sceAppInstUtilAppExists](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) (libSceAppInstUtil) - `sceAppInstUtilAppExists` writes 1 only for the running title's id, as another title cannot be launched (`sceSystemServiceLaunchApp` refuses). The meanings follow [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/AppInstUtil/AppInstUtil.cs#L18-L88). The results follow firmware 13.42 `libSceAppInstUtil.sprx` (read from disassembly, not measured on a console): initialization is counted and both calls always return 0, and `sceAppInstUtilAppExists` answers 0x80A30003 for a null pointer, then 0x80A31000 while the count is not positive. The console's service may still fail to connect after a successful initialization; that path isn't modelled. The non-zero value a console writes for an installed title is unmeasured
