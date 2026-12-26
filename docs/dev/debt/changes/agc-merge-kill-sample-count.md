# libSceAgcDriver

## add Functional

- [Occlusion counts of merging draws that kill under late tests](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - console counts are unmeasured. To match the late-test order of `DB_SHADER_CONTROL`, the pixel shader counts survivors for single-sample packed merges and the recorder combines that device counter with the query totals before resetting it. A draw that leaves the counter off in `DB_COUNT_CONTROL` gets a pipeline without the counter address and adds nothing. The counter dump ends an open render pass. These counted merges throw if the target has multiple samples or coverage samples, or if the GPU counter is unavailable, where a draw that leaves the counter off is refused too. The multisample count still needs comparison against an occlusion query. A shader that exports a sample mask cannot merge.
