# libSceAgcDriver

## add Functional

- [Recorded pipeline inputs](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputRecording.cpp) (libSceAgcDriver) - replay still uses the compiled pipeline journal, not the recorded inputs. Tessellation-capture pipelines, and draws with a stage that has neither a materialized input nor a supported generator, are not recorded. A stage that draw relocation patches with new shader data words is recorded as copied from its donor's request, so the checker reports it as substituted; a stage data hit, which only rewrites guest descriptor words, is recorded under its donor's request as an exact input. A compute input write that fails after the writer accepted it is not retried while the dispatch cache keeps the result. The store stops taking records at its size limit. Closes when: retranslation consumes the recorded inputs and reports which journaled pipelines it can reconstruct.
