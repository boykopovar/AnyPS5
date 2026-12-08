# libSceAgcDriver

## add Functional

- [Pipeline warm process limits](../../../core/libs/prx/libSceAgcDriver/tools/PipelineWarm.cpp) (libSceAgcDriver) - A warm takes an exclusive cache-use lock and refuses to start while a running workload holds the shared lock. A workload whose device starts during a warm is refused: the device constructor throws when it cannot claim the shared lock. The effect of the process memory and CPU bounds under sustained driver compilation is unmeasured. Every mode, `--dry-run` and the probe included, takes its claim through lock files in the cache directory, so a cache on a read-only mount cannot be inspected and fails as an unwritable cache. Closes when: a workload can wait for a running warm instead of being refused, the bounds have been exercised during sustained compilation, and dry-run and the probe read a read-only cache without a claim file.
