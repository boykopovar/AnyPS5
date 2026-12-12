# libSceAgcDriver

## add Functional

- [Compute input retranslation](../../../core/libs/prx/libSceAgcDriver/tools/PipelineRetranslate.cpp) (libSceAgcDriver) - The target store has no completion marker: a retranslation killed after the target journal was flushed and before its input records were appended leaves journal recipes without input records until the same retranslation runs again, which carries only what the store lacks. Closes when: the carry is published atomically with a completion marker.
