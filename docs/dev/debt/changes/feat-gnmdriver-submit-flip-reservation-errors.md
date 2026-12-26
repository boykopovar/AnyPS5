# libSceGnmDriver

## change [Command buffer writers]

- [Command buffer writers](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - the packets, register offsets and reserved sizes the `sceGnm` writers emit follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/gnmdriver/gnmdriver.cpp); they are not checked on a console. Submitted buffers run on the AGC executor: PS4 EOP, EOS, seven-dword RELEASE_MEM and SURFACE_SYNC packets are lowered to the eight-dword RELEASE_MEM and ACQUIRE_MEM (a RELEASE_MEM loses its compute header bit and its event bits above the type and index, and one with a destination select other than memory throws), constant engine buffers are merged into the draw buffer, type-2 filler packets are dropped, the CP_DMA prefetch of the PS4 SDK is a NOP, and a flip reservation for an interrupt flip throws once the handle has a registered display buffer.

## add Unknown function info

- [Flip reservations](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - the four known kinds `0x68750777`, `0x68750778`, `0x68750780` and `0x68750781` return `0x8029000A` without submitting when the handle has no registered display buffer, as measured on a PS5 with firmware 13.60 in the payload process (#31894); any other kind returns `0x80D11080`. With a registered display buffer, kinds `0x68750777` and `0x68750778` are patched and submitted, and the interrupt kinds `0x68750780` and `0x68750781` throw, as no packet here raises their interrupt; a flip with one is not measured.
