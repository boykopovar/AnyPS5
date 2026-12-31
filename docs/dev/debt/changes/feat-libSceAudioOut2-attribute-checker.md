# libSceAudioOut

## change [sceAudioOut2PortSetAttributesEx]

- [sceAudioOut2PortSetAttributesEx](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - forwards to `sceAudioOut2PortSetAttributes`. In firmware 13.42's `libSceAudioOut.sprx` ([disassembly](https://github.com/boykopovar/AnyPS5/issues/15133#issuecomment-6755377424)) the export sets one flag and jumps into the routine `sceAudioOut2PortSetAttributes` also enters, with the same `(port, attributes, count)`. The flag reaches only the attribute checker, where it adds ids 0x37 to 0x39 to the accepted ones. The console calls that checker only when bit 31 of the handle's low 32 bits is set, and it checks the whole list before applying anything. Handles here are small 1-based indices without that bit, so the host runs it for neither call, and what the three ids do is unread.
