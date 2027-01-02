# libSceAgcDriver

## add Functional

- [Depth planes written with a draw](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a D32_S8 slice that is copied into a sampled D32 depth array or cube, and a 32-bit storage image that goes back into a D32_S8 plane, are drawn through `FragDepth`. The draw stores denormals as zero (seen on an AMD integrated GPU) and NaN as -inf (seen on an RTX 3060 and an RTX 4050), where the copy keeps the words. `APS5_NO_DIRECT_PLANE_SLICES=1` and `APS5_NO_DEPTH_PLANE_DRAW=1` go back to the copies. No title is known to need either
