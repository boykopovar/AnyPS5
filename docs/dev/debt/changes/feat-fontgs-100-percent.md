# libSceFontGs

## change [sceFontGraphicsGnmSurfaceInit]

- [sceFontGraphicsGnmSurfaceInit](../../../core/libs/prx/libSceFontGs/Export.cpp) (libSceFontGs) - Neo mode is not console-measured, and the tiling branch for a macro tile over 1 KiB (0x266bc) throws `std::runtime_error`; no accepted tile mode and element size reaches it. Only the paths SurfaceInit can reach are ported: one fragment, one mip level, depth 1, pitch 0, no flags, so helpers 0x22550 and 0x22910 and the fragment, mip, pitch and block-compressed tiling branches are left out. Its result was compared with the PS4 10.71 body (offset 0x41e0) and its DataFormat, `Texture::init`, tiling and base-address helpers; it matched that machine code run off-console on about 55 million base and Neo configurations, and the console's own function in base mode on the six test configurations.
