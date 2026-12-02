# libSceAgcDriver

## change [CPU scanout decode]

- [CPU scanout decode](../../../core/libs/prx/libSceAgcDriver/Execution/src/DisplayBuffer.cpp) (libSceAgcDriver, PS4) - `ReadDisplayBuffer` decodes a display buffer on the CPU texel by texel, reading each texel at the offset its per-axis tables give; on a Ryzen 5 7500F (Windows, Release) a 1920x1080 decode takes about 7 ms for a `DisplayTilingGcn` buffer, 4 ms for a linear one, 7 ms for a 64 KiB tiled 8-bit one, 15 ms for a half-float one and 110 ms for a PQ one, which is spent converting PQ to SDR. It runs for a linear buffer at every flip, and for a tiled one only for a frame dump or screenshot read from guest memory, which happens when the flip finds no resident image pending: the first flip, or every flip while `APS5_STORE_AT_LABEL` or `APS5_EAGER_WRITEBACK` writes results back before the flip. A tiled flip itself is uploaded through `GpuColorTransfer::Upload` with the render-target tiling.
