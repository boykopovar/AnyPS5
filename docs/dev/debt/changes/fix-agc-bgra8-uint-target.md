# libSceAgcDriver

## add Functional

- [8_8_8_8 UINT color targets with an alternate component order](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - `COMP_SWAP` 1 renders into `R8G8B8A8_UINT` with the red and blue exports, and their write mask bits, exchanged, as for 16_16_16_16 UINT. Mesa's `ac_translate_colorswap` ([ac_formats.c](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/amd/common/ac_formats.c)) picks the swap from the channel order alone, not from the number type. No title is known to use it and it is not measured on a console. Closes when: measured on a PS5.
- [CB resolves between component orders](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - the host resolve copies channels in place, so a CB resolve whose source and destination share a Vulkan format but differ in `COMP_SWAP` does not reorder them. Between 8_8_8_8 UINT, 11_11_10 float and 1_5_5_5 UNORM targets, it throws; 4_4_4_4 UNORM resolves throw whatever the order; other formats copy the channels in the source order. What the console stores is not measured. Closes when: the resolve reorders the channels as measured on a PS5.
