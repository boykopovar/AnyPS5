# libSceAgcDriver

## add Functional

- [Skipped indirect dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchPrebuild.cpp) (libSceAgcDriver) - only the base compute pipeline is built. Captures refuse pending GPU writes and reads that need preparation, wait points or split calls. A capture whose program needs converted samples or layer-row samples is refused and does not record the requirement, so those programs are not prebuilt. A raw program replaced at a previously settled address can be missed by prebuild admission. The first dispatch that uses the program still builds the pipeline through the regular path. A prebuilt pipeline stays in the device compute cache and is recorded in the Pipeline Journal when it is built, whether or not a counted dispatch uses it. The byte budget counts the copied code, header, user data and captured regions, not the resource snapshot a queued job keeps.
