# libSceAgcDriver

## add Functional

- [Pipeline warm process limits](../../../core/libs/prx/libSceAgcDriver/tools/PipelineWarm.cpp) (libSceAgcDriver) - A warm takes an exclusive cache-use lock and refuses to start while a running workload holds the shared lock. A workload started during a warm can still continue with a warning and compete to save the pipeline cache. The effect of the process memory and CPU bounds under sustained driver compilation is unmeasured. Closes when: a workload waits for or refuses a running warm, and the bounds have been exercised during sustained compilation.
