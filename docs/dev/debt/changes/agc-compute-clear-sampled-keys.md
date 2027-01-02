# libSceAgcDriver

## add Functional

- [Compute clears of pending images](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - sampled reads recognize a uniform DCC clear when compute dispatches changed every key in the view to that code after the image write. The driver compares the overlapping bytes of ordinary imported and copied buffers before and after each dispatch. A store of the same value leaves no evidence, so a clear can still read as a pending draw. A CPU write racing an imported buffer between the two copies can look like a shader write. Sparse buffers, mirrors and writes outside declared buffer ranges have no such tracking. The copies and barriers add work for dispatches whose writable buffers overlap pending keys. The cost and console behavior are unmeasured.
