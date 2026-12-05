# libSceAgcDriver

## add Functional

- [Pipeline input shutdown](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineInputs.cpp) (libSceAgcDriver) - A stalled or unavailable cache filesystem can prevent the shutdown input-loss marker from being saved. The driver reports a publication error or timeout on stderr. Closes when: interrupted input recording leaves durable loss information even if publication cannot finish before shutdown.
