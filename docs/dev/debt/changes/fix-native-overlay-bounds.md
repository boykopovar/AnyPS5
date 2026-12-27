# libSceVideoOut

## change [Overlay output bus]

- [Overlay output bus](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut, libSceAgcDriver) - blends encoded 8-bit values with premultiplied alpha, inferred from 527,020 translucent texels in PPSA01670. Console blend color space and placement of differently sized planes remain unverified. In `native` the overlay fits the displayed main rectangle and keeps its aspect ratio. `keep`, `stretch` and an overlay shown alone use the window bounds. Captures fit the overlay to the capture extent. 10-bit, PQ and float overlays throw. An overlay update appears at the next main flip. HDR10 output and CPU-decoded dumps (`APS5_NO_GPU_DUMP`, HDR10) show only the main plane. Each present detiles a non-resident overlay on the CPU, using a staging buffer and device-local image of width x height x 4 bytes per present slot (`FlipInFlight() + 1`, 2 by default).
