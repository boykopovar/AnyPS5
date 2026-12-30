# libSceAgcDriver

## add Functional

- [Depth draws of several targets beside a queued draw](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a target that takes a depth plane stores the pending draws of the plane's other targets first, except while a queued draw still reads that memory. Until then the new target does not see those draws. If it draws as well, only the later draw of a shared 64 KiB block reaches memory: texels of that block that only the earlier, larger target covers keep their old value. Checked by `agc_driver_depth_plane_two_sizes`, which covers two and three targets beside such a read. Closes when: a store can be ordered after a queued read.
