# shader

## add Functional

- [Loads after a spanned wave's store wait](../../../core/shader/recompiler/SpirvBackend/src/SpirvFlowEmitter.cpp) (shader recompiler) - a host driver may still return the old value of a store made by the other half of the wave. In a wave64 program spanned over two 32-lane host subgroups, `s_waitcnt_vscnt` is an `OpControlBarrier` with acquire/release semantics on buffer and image memory. It orders the two halves, but the accesses are not all visible across it: buffer accesses without GLC or DLC usually go through a variable with no `Coherent` decoration, most storage images have none either, and an address access without them is usually a plain `OpLoad` or `OpStore`. A wrong value was not reproduced on a Radeon 8060S ([WaveStoreLoad.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/WaveStoreLoad.cpp)). Closes when: these accesses are coherent or use the Vulkan memory model (`MakePointerVisible`), tested on a host with 32-lane default subgroups.
