# libSceAgcDriver

## add Functional

- [Stores over a pending depth clear](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a single-sample depth surface drops a clear noted from a fill of the plane when the plane was stored after that fill, and a clear noted from HTILE when the plane was stored after it and every HTILE word is expanded (`ForgetOverwrittenClears`). The console decides per tile: HTILE with only some tiles expanded keeps the clear for the whole surface here. Two kinds of stores are not seen, so the clear stays: a CPU store into memory that is not write-watched, and any store over a plane fill of at most 64 KiB by a DMA packet. Seen in PPSA15508, whose compute copies a finished depth buffer over one that was cleared earlier in the frame. Pinned by `agc_driver_depth_clear_overwritten`.
