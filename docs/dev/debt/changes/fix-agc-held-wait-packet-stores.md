# libSceAgcDriver

## add Functional

- [Waits held at submit](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Queues/Submission.cpp) see the COPY_DATA, DMA_DATA, DUMP_CONST_RAM and over-64-byte WRITE_DATA stores of their own submission only as it was submitted. Such a store in an earlier submission that has not finished, or in an indirect buffer rewritten after submit, does not count, so a WAIT_REG_MEM on its label that memory satisfied at submit can pass before the store lands.
