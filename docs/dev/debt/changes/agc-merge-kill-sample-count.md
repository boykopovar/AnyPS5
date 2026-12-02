# shader

## change [Packed color target merges (4_4_4_4 partial writes, 11_11_10 float blending), refused draws]

- [Packed color target merges (4_4_4_4 partial writes, 11_11_10 float blending), refused draws](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvModuleSetup.cpp) (shader recompiler) - a merge into a one-sample target throws when its shader exports depth, stencil or a sample mask, uses alpha-to-coverage or a quad sample mask, kills pixels under late tests in a draw that writes depth or stencil (a depth write, or a stencil test with a nonzero write mask and a non-keep operation), or writes guest memory (stores, atomics, GDS) under late tests in a draw with a depth, stencil or depth-bounds test, as the forced early tests would drop the writes of rejected pixels. On an RTX 4070 SUPER (driver 610.88) a fragment killed after early tests still wrote depth, and `FragDepth` was ignored with `EarlyFragmentTests`, so the depth write cannot move after the shader there.

# libSceAgcDriver

## add Functional

- [Occlusion counts of merging draws that kill under late tests](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - not measured on a console. A draw that merges a packed color target in the pixel shader and kills pixels under late tests runs with early tests, so it is left out of the occlusion queries and its pixel shader adds one sample for each invocation that survives the kill (a pixel of a one-sample target) to a device counter; the recorder copies that counter into the sample total before each counter dump and zeroes it. That the console counts these draws' samples after the kill follows the late-test order of `DB_SHADER_CONTROL`. A dump that follows such a draw inside a render pass ends the pass. Such a draw to a multisampled target throws while samples are counted, because one invocation covers several samples and the counter counts invocations. Without the GPU occlusion counter (no buffer device address, or its compute pipelines failed) such a draw throws while samples are counted.
