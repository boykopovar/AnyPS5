# libSceAgcDriver

## add Functional

- [Packed color target merges that kill pixels and write depth](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - a one-sample merge whose draw kills under late tests and writes depth, with `ZFUNC` EQUAL, LEQUAL, GEQUAL or ALWAYS, is drawn twice: without the packed target's `CB_TARGET_MASK` bits, then with only them, no depth write and `ZFUNC` EQUAL. Where two of the draw's fragments overlap, only the one whose depth remains blends; the console blends each fragment that passes, in order. These are not split and throw whole: a compare that fails at equal depth (LESS, GREATER, NOTEQUAL), the depth-bounds test, a program that may write guest memory (a store, atomic, GDS operation or unfollowed jump), a depth clear, a merge into two color targets, a shader any merge refuses (depth, stencil or sample mask export, a quad sample mask), and a device without `fragmentShaderPixelInterlock` or `shaderStorageImageReadWithoutFormat`.

# shader

## change [Packed color target merges (4_4_4_4 partial writes, 11_11_10 float blending), refused draws]

- [Packed color target merges (4_4_4_4 partial writes, 11_11_10 float blending), refused draws](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvModuleSetup.cpp) (shader recompiler) - a merge into a one-sample target throws when its shader exports depth, stencil or a sample mask, uses alpha-to-coverage or a quad sample mask, kills pixels under late tests in a draw that writes depth or stencil unless the driver splits it ([libSceAgcDriver](libSceAgcDriver.md)), writes guest memory (stores, atomics, GDS) under late tests in a draw with a depth, stencil or depth-bounds test, as the forced early tests would drop the writes of rejected pixels, or kills pixels under late tests after the game has read an occlusion counter, as the early tests would count them. On an RTX 4070 SUPER (driver 610.88) a fragment killed after early tests still wrote depth, and `FragDepth` was ignored with `EarlyFragmentTests`, so the depth write cannot move after the shader there.
