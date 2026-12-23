# libSceAgcDriver

## add Functional

- [WAIT_REG_MEM delivery while the GPU lock is held](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Synchronization/WaitMemory.cpp) (libSceAgcDriver) - a waiter on a queue other than zero with the label shortcut on parks forever on a label whose value only a pending recorder completion writes while queue 0 records: no table entry, no behind-completion refusal, queue 0 not dormant, so the reap predicate stays false and the completion of the wall of issue #28859 never runs. APS5_WAIT_DELIVERY_REAP reaps pending completions past the label flush deadline; APS5_ALLOC_RELEASES_GPU_LOCK frees the GPU mutex around vkAllocateMemory, held for minutes under memory pressure. Not covered: the synchronous pipeline build a dispatch miss falls back to runs under the GPU lock, and a background build waiting on the compile budget stalls the submission that joins it.
