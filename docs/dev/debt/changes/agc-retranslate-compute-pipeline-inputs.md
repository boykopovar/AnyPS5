# libSceAgcDriver

## add Functional

- [Compute input retranslation](../../../core/libs/prx/libSceAgcDriver/tools/PipelineRetranslate.cpp) (libSceAgcDriver) - The target store has no completion marker: a retranslation killed after the target journal was flushed and before its input records were appended leaves journal recipes without input records until the same retranslation runs again, which carries only what the store lacks. A title's journal writer can still append journal and input records for a moment after its device has released the shared cache claim, so a warm started in that moment can race those appends on the input store. Closes when: the carry is published atomically with a completion marker and a device drains its journal writer before it releases the claim.
