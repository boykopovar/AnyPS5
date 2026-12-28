# libSceAgcDriver

## add Functional

- [Stores into a stencil plane of a later slice](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a shader stores into the stencil plane of a later slice through a plain-layout storage image, and the plane is bound afterwards. The image is written to memory and the plane loaded from there, except in two cases that keep the texel-for-texel copy of the image, which puts the stored texels at the wrong places: a queued draw still reads that memory, or a surface of another size had the plane last; then a store between the two can also leave zeros in memory. An image in another tile mode, such as a linear one, is always copied that way. Checked by `agc_driver_depth_plane_buffer_memory`. Closes when: a surface also stores the plane of a previous owner of another size, a store can be ordered after a queued read, and an image in another tile mode is never copied into a plane.
