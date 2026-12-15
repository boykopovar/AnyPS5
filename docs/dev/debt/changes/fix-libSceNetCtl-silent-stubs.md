# libSceNetCtl

## add Functional

- [sceNetCtlTerm](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - clears the callback table that `sceNetCtlRegisterCallback` fills, as [KytyPS5's NetCtlTerm](https://github.com/KytyPS5/KytyPS5/blob/9e41d8320a2774b303fbad344c2347e8d0292e83/src/libs/network.cpp#L3625-L3633) does (its NetCtlInit does nothing, as here), so a later `sceNetCtlUnregisterCallback` of those IDs answers `SCE_NET_CTL_ERROR_ID_NOT_FOUND`. The library stays initialized, and the IPv6, NpToolkit and ForLib tables are kept, as that source has one table; whether the console's Term does either is unmeasured (shadPS4 only stubs it). Closes when: measured on a PS5

## change [libSceNetCtl initialization]

- [libSceNetCtl initialization](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - the library starts initialized, as titles find it: it is the internal sysmodule `0x80000009`, and several titles register and check NetCtl callbacks without importing `sceNetCtlInit`. One affected title executes `int 0x42` at start-up unless `sceNetCtlRegisterCallback` returns 0. So the supplied module's `SCE_NET_CTL_ERROR_NOT_INITIALIZED` answers are unreachable: `sceNetCtlTerm` clears the IPv4 callback table but keeps the library initialized. Whether the console's process start or the module's start sets that state is not measured.

## add Silent stubs

- [sceNetCtlApRpRegisterCallback, sceNetCtlApRpUnregisterCallback, sceNetCtlApRpCheckCallback, sceNetCtlApRpClearEvent](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - return 0 and read no argument, as the supplied native module's ApRp exports do (own analysis of that module, recorded above, not measured on a console), so the console does nothing here either; what is unknown is the real parameter list, declared as none. The remote-play access point they would serve is system software, and no caller was found in the supplied system-library decompilations; their ApCp siblings throw. Nothing shows a title imports these, so the console's answer is kept instead of a throw. Closes when: a title or console measurement gives their arguments and callback table

- [sceNetCtlApRpGetState, sceNetCtlApRpGetInfo, sceNetCtlApRpGetResult](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - return 0 without writing any output, as the supplied native module does (same source, not measured on a console), and consume no arguments, so a caller's output buffer stays as it was. `sceNetCtlApGetState` and `sceNetCtlApGetInfo` of libSceNetCtlAp model no access point as the stopped state and `NOT_STARTED`; the ApRp forms cannot, as the module's answer is a bare success. Closes when: a console measurement gives the output layouts these would fill

- [sceNetCtlApRpStart, sceNetCtlApRpStartConf, sceNetCtlApRpStartWithRetry, sceNetCtlApRpStop](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - return 0 and start or stop nothing, as the supplied native module does (same source, not measured on a console): the host has no remote-play access point, and after a Start the Get exports above still report nothing. The configuration of StartConf and the retry policy of StartWithRetry have no described meaning. Closes when: a host access point exists for libSceNetCtl, or a console measurement gives the arguments and the events a start raises
