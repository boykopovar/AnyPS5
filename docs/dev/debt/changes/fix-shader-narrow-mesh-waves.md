# shader

## change [Mesh cull flag]

- [Mesh cull flag](../../../core/shader/recompiler/SpirvBackend/src/SpirvModuleEmitter.cpp) (shader recompiler) - not run on a hardware driver: every mesh shader writes a primitive's `CullPrimitiveEXT` as `false` and then `true` under a branch on the cull decision, not as the computed bool. The branch works around llvmpipe (Mesa 25.2.8, LLVM 20.1.2), where storing a computed bool, or an `OpSelect` of two constants, into `CullPrimitiveEXT` aborted PPSA21564's mesh draw and 6 of the 8 `agc_driver_mesh*` tests with `LLVM ERROR: Cannot emit physreg copy instruction`. Drop the branch once a fixed Mesa is the minimum.

## change [NGG host subgroup layout]

- [NGG host subgroup layout](../../../core/shader/recompiler/SpirvBackend/src/SpirvEmitter.cpp) (shader recompiler) - wave64 mesh programs run on 32- or 64-lane host subgroups. On a host subgroup narrower than the wave (llvmpipe's 8 lanes) a mesh program takes the lane from its invocation index and exchanges ballots, lane reads and `v_readfirstlane_b32` through workgroup memory, with separate slots for each wave of the group. Where that would put a workgroup barrier into control flow that differs between the invocations of the group, the program keeps them inside the host subgroup and logs `[wave-exchange]` or `[wave-readfirstlane]`; a ballot then holds the lanes of one host subgroup only. A program whose exchange memory and LDS together do not fit into `maxMeshSharedMemorySize` is refused; no title with such a program is known. Run on llvmpipe only, not on a hardware driver.

# libSceAgcDriver

## add Functional

- [Mesh draw arguments on llvmpipe](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - on llvmpipe every direct mesh draw gets an argument record with an empty restart table, not a null address. Mesa's [`visit_load_global`](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/gallium/auxiliary/gallivm/lp_bld_nir_soa.c) (26.2.6 and main of 2026-12-26) loads from an address that is the same in all lanes without looking at the execution mask, so the shader's null check does not keep it from reading there. Other loads under a condition, of the driver's or of a title's shaders, can still stop llvmpipe that way. Drop it once a fixed Mesa is the minimum.
