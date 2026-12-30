# libSceAgcDriver

## add Functional

- [Waits held at submit](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Queues/Submission.cpp) - a WAIT_REG_MEM whose value was in memory at submit passes even if its label has changed when the queue reaches it, as the title may reset a label once its release is seen; the CP reads memory only when it reaches the wait. A wait is not held if its own submission before it, or an earlier submission of its queue that has not finished, stores its label with RELEASE_MEM, WRITE_DATA, COPY_DATA, DMA_DATA or DUMP_CONST_RAM. Such a store counts until its submission has finished, also when it has already run or a COND_EXEC skips it: the wait then needs the value in memory. Stores behind a REWIND, or that the GPU writes into a buffer after submit, count once the queue reads them. A store of the queue that is still on the GPU counts as well, except a DMA_DATA fill of more than 64 KiB. Stores of other queues do not count.
