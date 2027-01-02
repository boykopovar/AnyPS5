# libSceAgcDriver

## add Functional

- [Stores into a stencil plane of a later slice](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a shader stores into the stencil plane of a later slice through a plain-layout storage image, and the plane is bound afterwards. The image is written to memory and the plane loaded from there, except in two cases that keep the texel-for-texel copy of the image, which puts the stored texels at the wrong places: a queued draw still reads that memory, or a surface of another size had the plane last; then a store between the two can also leave zeros in memory. While such a read is queued, texels that a shader stores after a draw into the plane are also lost, in every slice, in a depth plane only with host imports. Checked by `agc_driver_depth_plane_buffer_memory`. Closes when: a surface also stores the plane of a previous owner of another size and a store can be ordered after a queued read.
