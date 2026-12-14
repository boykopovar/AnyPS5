# libSceAgcDriver

## add Functional

- [New single-sample depth surfaces without HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - Only a new D32 surface in 64KB_Z_X tiling starts from its plane in guest memory; D16 surfaces and other tilings created without HTILE and with nothing to inherit or take from storage start at `DB_DEPTH_CLEAR`, so plane bytes the CPU wrote before the first bind are not seen. A D32 surface is not seeded either when its plane is the memory of a live multisampled color target, or, on a device without `VK_EXT_depth_range_unrestricted`, when the plane holds a texel outside [0, 1] or a NaN. CPU writes after a bind to plane pages that are not write-watched are not seen at later binds. A surface whose creation batch a failed submit discarded is resynced from its plane at the next bind, but its image keeps the layout that batch would have set.
