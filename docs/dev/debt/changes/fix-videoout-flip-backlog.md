# libSceVideoOut

## add Functional

- [sceVideoOutWaitVblank](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - besides the next vblank it waits until the presenter has read the linear display buffer of every flip that the calling thread submitted and that is due by that vblank, because a flip takes effect on the console at its vblank and here when the presenter gets to it. Not covered: a title that waits in another thread than the one that flips, or paces itself by the vblank event, `sceVideoOutGetVblankStatus` or a sleep; it can still draw over a linear buffer before it is read. Flips of a slave port and tiled buffers are not waited for. Closes when: a flip's picture is taken at its vblank.
- [Flip vblank](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - a flip that becomes ready after the previous flip's interval has passed is due at once, at the vblank that was last counted, not at the next one. How close to a vblank a console flip can be submitted and still take effect at it is unmeasured.
