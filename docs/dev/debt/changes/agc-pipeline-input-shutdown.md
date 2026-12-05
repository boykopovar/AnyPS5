# Pipeline input shutdown

## add Functional

- [Pipeline input shutdown](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputs.cpp) (libSceAgcDriver) - A timed-out shutdown retains a generation-bound marker beside the input store. If the marker cannot be written, the process reports the loss on stderr. Closes when: the store records a durable shutdown refusal even when the marker cannot be written.
