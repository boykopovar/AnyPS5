# libSceAgcDriver

## add Functional

- [Graphics create trace](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Pipeline.cpp) (libSceAgcDriver) - the stage module field identifies the packed shader before pipeline-time SPIR-V edits. The specialization field covers the constant IDs and values passed to Vulkan, except the atomic lock table's device address, of which it covers the constant IDs only. Closes when: the trace also identifies the module after pipeline-time SPIR-V edits.
