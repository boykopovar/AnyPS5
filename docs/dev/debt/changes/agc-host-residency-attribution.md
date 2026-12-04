# libSceAgcDriver

## add Functional

- [Windows host residency attribution](../../../core/libs/prx/libSceAgcDriver/Execution/src/HostMemorySplit.cpp) (libSceAgcDriver) - heap attribution uses header recognition. Layouts the report cannot identify fall into the other private allocation classes. Working-set queries can race with allocations or fail for part of the walk. Closes when: Windows exposes a stable query that classifies every allocation and its working-set pages atomically
