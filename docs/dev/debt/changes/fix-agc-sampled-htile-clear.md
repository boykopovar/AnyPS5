# libSceAgcDriver

## add Functional

- [HTILE clears seen when a depth plane is sampled](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - when a pipe-aligned `SW_64KB_Z_X` texture names the HTILE of a one-sample depth surface, words written since the last look are read as at a bind. If every word marks the depth or the stencil cleared, each surface that holds the plane with that HTILE takes the clear with the value of its last bind. The console returns 0.0 or 1.0 by bit 31 of the word (measured on gfx1036). The words stay in memory: the next bind clears again with its own value, and a second clear stored before a bind reads them is not seen. A dispatch that only may write the HTILE is not waited for; its clear is seen once it finished. Not covered: textures with several mip levels, PS4 textures, HTILE under a multisampled depth target and metadata with only some tiles cleared.
