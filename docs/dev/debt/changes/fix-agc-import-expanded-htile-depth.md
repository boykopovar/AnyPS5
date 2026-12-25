# libSceAgcDriver

## add Unknown function info

- [Native multisampled depth import from expanded HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - not measured on a console. When every word of a depth-only HTILE has ZMask 15, a new 2, 4 or 8 sample D32 or D32 S8 target takes its samples from the depth plane, as the D32 entries without HTILE state; the words' other bits are not read. HTILE that is only partly expanded, or holds compressed tiles, throws, as do D16, stencil in HTILE, PS4 targets and a depth plane under a multisampled colour target. Writing a surface back stores its HTILE expanded even when the guest had only cleared it, so a guest store over the plane after that is read back, where the console would still read the clear value.
