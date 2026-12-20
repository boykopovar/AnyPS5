# libSceAgcDriver

## add Functional

- [Pipeline SPIR-V release](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Pipeline.cpp) (libSceAgcDriver) drops the resident pages of SPIR-V mapped from the shader disk cache or a cache pack once a pipeline's shader modules exist, and the [pipeline journal](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineJournal.cpp) drops them again after it encodes a new module. With `APS5_LOG_PIPELINE_BUILD_START`, a graphics pipeline reads its words after the release, so that diagnostic run keeps them resident. The first and last page of a release can hold neighbouring cache pack bytes, which their next reader faults back in from the file. No test measures residency after a pipeline build, so removing the release calls leaves every test passing
