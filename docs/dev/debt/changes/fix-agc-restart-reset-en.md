# libSceAgcDriver

## add Functional

- [MATCH_ALL_BITS of the primitive restart register](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - bit 1 of `GE_MULTI_PRIM_IB_RESET_EN` is ignored. With `RESET_EN` and `MATCH_ALL_BITS` both set, 16-bit indices and a reset index of 0xffffffff, the index 0xffff still restarts the primitive, although it does not match all 32 bits.
