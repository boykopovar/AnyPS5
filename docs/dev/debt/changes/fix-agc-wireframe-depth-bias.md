# libSceAgcDriver

## change [Point and line polygon modes]

- [Point and line polygon modes](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - Different polygon types with both faces visible throw. Points require a one-pixel size (`PA_SU_POINT_SIZE = 0x00080008` within `PA_SU_POINT_MINMAX`), no per-vertex size and `VK_KHR_maintenance5`. Lines use default rasterization at `PA_SU_LINE_CNTL.WIDTH / 8` pixels. Zero widths and widths outside the device's `wideLines`, `lineWidthRange` or `lineWidthGranularity` support throw. Both modes throw on rectangle lists. Line mode supports bias only on triangles that need no face split. Splitting would reorder primitives and replay vertex writes. Point polygon mode with depth bias still throws. See the [AMD CIK register reference](https://www.amd.com/content/dam/amd/en/documents/radeon-tech-docs/programmer-references/CIK_3D_registers_v2.pdf). Console rasterization of these points and lines is unmeasured.
