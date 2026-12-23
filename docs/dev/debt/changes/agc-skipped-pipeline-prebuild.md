# libSceAgcDriver

## add Functional

- [Skipped indirect dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchPrebuild.cpp) (libSceAgcDriver) - at most 64 pipelines and 32 MiB of SPIR-V are built per run; the pipelines of later skips are built by their first counted dispatch. A pool of fewer than three threads (`APS5_PREBUILD_THREADS`) builds none. A build that has started is not interrupted: it holds its share of the background compile limit, so a look-ahead build that does not fit beside it waits, and shutdown and device replacement wait for it. Builds still queued when a window replaces the device are dropped and keep their share of the limit. A prebuilt pipeline stays in the device compute cache and the Pipeline Journal whether or not a counted dispatch uses it.
