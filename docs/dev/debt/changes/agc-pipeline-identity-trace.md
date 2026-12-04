# libSceAgcDriver

## add Functional

- [Pipeline identity trace](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineJournal.cpp) (libSceAgcDriver) - a graphics draw can build the same recipe while replay still builds it. This can put the terminal load outcome after the first-use line. A graphics pipeline built by replay has a load outcome only. The bounded profile writer can report incomplete coverage when it drops output. Closes when: graphics builds join in-flight replay and the trace accounts for dropped identity events.
