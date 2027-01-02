# libSceAgcDriver

## add Unknown function info

- [Native multisampled depth import from expanded HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - not measured on a console. When every word of an HTILE that holds no stencil has ZMask 15, in the depth-only or the depth and stencil layout, a new 2, 4 or 8 sample D16, D32 or D32 S8 target takes its samples from the depth plane, as the D32 entries without HTILE state; a D16 texel is drawn into the host image as `n / 65535`, which rounds back to `n`; the words' other bits are not read. HTILE that is only partly expanded, or holds compressed tiles, throws, as do stencil in HTILE, PS4 targets and a depth plane under a multisampled colour target. Writing a surface back stores its HTILE expanded even when the guest had only cleared it, so a guest store over the plane after that is read back, where the console would still read the clear value.
