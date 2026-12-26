# libSceVideoOut

## add Functional

- [Flip vblank](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - a flip that becomes ready after the previous flip's interval has passed is due at once, at the vblank that was last counted, not at the next one. How close to a vblank a console flip can be submitted and still take effect at it is unmeasured.
