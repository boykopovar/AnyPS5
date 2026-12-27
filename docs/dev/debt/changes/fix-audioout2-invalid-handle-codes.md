# libSceAudioOut

## add Functional

- [AudioOut2 port handles](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - a second `sceAudioOut2PortDestroy` on a port answers 0x80268009 until a later `sceAudioOut2PortCreate` reuses its handle, and a port handle that was never handed out answers 0x80268001 from `sceAudioOut2PortDestroy`, `sceAudioOut2PortGetState` and `sceAudioOut2PortSetAttributes`, as [obSCEne](https://github.com/project-oops/obSCEne/tree/de5efc406319ade18df00654025494804405a7fb/reports/hardware) logged on a PS5 (payload process, logged as firmware 12.40; a title process may differ). Chosen, not measured: 0x80268009 from `sceAudioOut2PortDestroy` for a port released with its context, 0x80268001 from the other port calls for a destroyed port and from `sceAudioOut2PortDestroy` for a handle that a failed `sceAudioOut2PortCreate` could not write, and the same codes from the `Lo` calls.
