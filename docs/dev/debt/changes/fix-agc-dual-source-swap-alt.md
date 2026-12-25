# libSceAgcDriver

## change [Dual-source blending]

- [Dual-source blending](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) is not measured on the console. The MRT1 export is taken as the second source of the MRT0 blend, as RADV and radeonsi program it, and the CB is taken to blend both sources in export order before the target's `COMP_SWAP`, as the SI and CIK `CB_TARGET_MASK` text quoted under blending into reversed-order color targets describes. So when that swap only exchanges red and blue (`SWAP_ALT` of 1_5_5_5, 8_8_8_8, 2_10_10_10 and 16_16_16_16, `SWAP_STD_REV` of 5_6_5), both sources get it. RADV gives `CB_COLOR1_INFO` no format for the second source, and the Vulkan CTS dual-source tests on 1_5_5_5, 2_10_10_10 and 4_4_4_4 `SWAP_ALT` targets are not listed as failing on RADV in Mesa CI. What the CB does with other export or target layouts is unknown, so they throw.
