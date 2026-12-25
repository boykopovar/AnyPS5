# libSceAgcDriver

## add Functional

- [Pipeline input shutdown](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputs.cpp) (libSceAgcDriver) - A stalled or unavailable cache filesystem can prevent the shutdown input-loss marker from being saved. The driver reports a publication error or timeout on stderr. A saved marker is never retracted: a write that finishes after the marker was saved still leaves its store generation marked as incomplete, and a marker with an unknown generation marks every later store at that path as incomplete until the store's `.incomplete` file is deleted. The marker is read from beside the store being checked, so a store copied without its `.incomplete` file is checked as if no write was lost. Closes when: interrupted input recording leaves durable loss information even if publication cannot finish before shutdown, a later complete drain retracts the marker, and the loss information travels inside the store.
