# libSceAgcDriver

## add Functional

- [Pipeline journal stage encoding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineJournal.cpp) (libSceAgcDriver) - a journal module stores only the stage result fields that pipeline creation reads (`encodeStage`); replay builds from a result whose other fields are defaults, so a pipeline creation path that starts reading another existing field would build a replayed pipeline from its default. The pinning test compares identities, set layouts, push constant stages and the store key of stored and full results, and size guards (Linux x86-64, libstdc++) flag new fields; a new read of an existing field is not caught. After a front-end change, pipelines whose stages changed stay until the replay limits or the size cap cut them (after every pipeline used since) and are rebuilt each boot until then, a driver pipeline cache hit each; the cost over many changes is not measured.
