# libSceAgcDriver

## change [Unmapped depth planes]

- [Unmapped depth planes](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): a drawn depth or stencil plane whose guest memory the title unmapped before it was stored is not stored. Where memory was unmapped and mapped again since the plane's last draw or clear, only the depth units overlapping it are dropped, but a stencil plane is dropped whole, including the results of its units outside that range. A one-time warning names the depth plane. What the console does with such a store is not known. A native multisample depth surface keeps its mapped plane parts current through host result capture and HTILE clear dispatch after some or all of a plane is released; released pages are skipped and read as zeros. Readable planes without write permission retain the unsupported-store failure and their pending results.
