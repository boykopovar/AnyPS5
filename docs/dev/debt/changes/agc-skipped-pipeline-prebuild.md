# libSceAgcDriver

## add Functional

- [Skipped indirect dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchPrebuild.cpp) (libSceAgcDriver) - at most 64 pipelines and 32 MiB of SPIR-V are built per run; the pipelines of later skips are built by their first counted dispatch. A pool of fewer than three threads (`APS5_PREBUILD_THREADS`) builds none. A build that has started is not interrupted: it holds its share of the background compile limit, or its place in the queue for it, so a look-ahead build that does not fit beside it or comes after it waits, and shutdown waits for it. When a window replaces the device, queued builds are dropped, one that waits for a compile slot or for memory is stopped and one that compiles is waited for; all keep their share of the limit. A prebuilt pipeline stays in the device compute cache and the Pipeline Journal whether or not a counted dispatch uses it.
