# shader

## add Functional

- [Indexed shader buffer descriptors](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (libSceAgcDriver) - a load through a buffer descriptor of type 3 reads base + index + soffset + immediate, ignoring the stride field, within NUM_RECORDS bytes. Hardware does not: on a PS5 (firmware 12.20), gfx1010 and gfx1036 every vector load through TYPE 3 leaves its destination VGPR unchanged and reads nothing, for every OOB_SELECT and stride, swizzled or not. PPSA38500 story compute dispatches reach this path, so its loads get data the console does not return. Swizzled descriptors and stride-style OOB_SELECT modes throw. Closes when: loads through TYPE 3 keep the destination, as #21199 does for TYPE 2.
