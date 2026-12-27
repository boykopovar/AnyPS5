# libSceAgcDriver

## add Functional

- [Normalized S# clamp modes 4, 5 and 7](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) map to `CLAMP_TO_BORDER` (4) and `MIRROR_CLAMP_TO_EDGE` (5, 7). Under point XY filters mode 4 on X or Y maps to `CLAMP_TO_EDGE`, as measured, unless a gather uses the S# or it is read directly through the bindless heap; samples sharing it then keep the border too. RDNA2 (gfx1036, AMD Windows driver 32.0.21045.16010, [hardware oracle](../HW_ORACLE.md), `image_sample_lz`) differs: point mode 7 mirrors once on [-1, 0) and reads the border from x >= 1 and x < -1; bilinear modes 4 and 5 return half the edge texel and half the border past the edges, and mode 7 blends the border into the last texel. AnyPS5 returns the border for bilinear mode 4 and the edge texel for 5 and 7. Not measured: mode 4 on Z, in 2D gathers and for a linear S# forced to point filters; the PS5's gfx1013.
