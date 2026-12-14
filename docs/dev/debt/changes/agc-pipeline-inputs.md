# libSceAgcDriver

## add Functional

- [Recorded pipeline inputs](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputRecording.cpp) (libSceAgcDriver) - the opt-in input store records compute requests and graphics recipes with their materialized stage inputs. Replay still uses the compiled pipeline journal. Graphics pipelines with tessellation capture are omitted, as are draws whose stage reuses a variant patched with new shader data words (the patched result has no materialized request of its own), and the store requires an exact materialized input or supported generator for each stage. The input store stays in the journal's cache directory and stops taking new records at its size limit. A compute pipeline whose queued input write fails after the writer accepted it is not captured again while the dispatch cache keeps the compiled result. Closes when: retranslation consumes the recorded inputs and reports which journaled pipelines it can reconstruct.
