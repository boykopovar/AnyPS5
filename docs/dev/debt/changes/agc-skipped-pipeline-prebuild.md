# libSceAgcDriver

## add Functional

- [Skipped indirect dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchPrebuild.cpp) (libSceAgcDriver) - a skip that finds 64 prebuilds or 256 MiB of SPIR-V outstanding is dropped, not queued. A prebuilt pipeline stays in the device compute cache and the Pipeline Journal whether or not a counted dispatch uses it.
