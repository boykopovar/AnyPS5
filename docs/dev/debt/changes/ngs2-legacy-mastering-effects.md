# libSceNgs2.native

## add Functional

- [Legacy custom mastering](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) shares the host ChannelMixer and peak-meter state logic with the native provider for single-buffer racks with null module options. Project Zero and BLUE REFLECTION Quartet create this rack through the legacy provider. The legacy console's module checks and rendered output are unverified. Non-null module options, the Output module, active peak-meter state and voice parameter `0x40030001` remain unsupported.
