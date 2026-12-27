# libSceAgcDriver

## add Functional

- [Pipeline input recording](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputRecording.cpp) (libSceAgcDriver) - the compute parts of a split table call are journaled without input records, because the dispatch builds each part from its own derived request in `CompileSplitTableCallParts` and does not record it, so `agc_pipeline_inputs_check` counts those pipelines as unmatched
