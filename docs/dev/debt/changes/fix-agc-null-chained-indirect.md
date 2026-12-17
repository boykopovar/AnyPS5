# libSceAgcDriver

## add Functional

- [Chained indirect buffers](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Queues/Submission.cpp) - a chained `INDIRECT_BUFFER` whose target is null ends the chain instead of failing the null-address check. PPSA34056 submits such a terminator before its first shader; the console result for a null target is not measured. Closes when: measured on a PS5.
