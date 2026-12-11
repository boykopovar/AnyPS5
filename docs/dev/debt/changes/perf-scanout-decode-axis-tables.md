# libSceAgcDriver

## change [CPU scanout decode]

- [CPU scanout decode](../../../core/libs/prx/libSceAgcDriver/Execution/src/DisplayBuffer.cpp) (libSceAgcDriver, PS4) - `ReadDisplayBuffer` decodes a display buffer on the CPU through specialized format loops, copying linear buffers directly, reading tiled buffers via per-axis tables and using a lookup-table sRGB encoder for PQ-to-SDR; on a Ryzen 5 7500F (Windows, Release) a 1920x1080 decode takes about 1.6 ms for `DisplayTilingGcn`, 1.0 ms for linear, 1.8-2.8 ms for 64 KiB tiled 8-bit, 8.8 ms for half-float and 16-36 ms for PQ (~26 ms on live 1080p content). It runs on every linear flip, and on a tiled flip only for a frame dump or screenshot read from guest memory when no resident image is pending (first flip, or under `APS5_STORE_AT_LABEL` / `APS5_EAGER_WRITEBACK`). A tiled flip itself uploads through `GpuColorTransfer::Upload`.
