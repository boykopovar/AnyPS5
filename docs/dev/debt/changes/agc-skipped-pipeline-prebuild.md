# libSceAgcDriver

## add Functional

- [Skipped indirect dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchPrebuild.cpp) (libSceAgcDriver) - only the base compute pipeline is built. Captures refuse pending GPU writes and reads that need preparation, wait points or split calls. A capture whose program needs converted samples or layer-row samples is refused and does not record the requirement, so those programs are not prebuilt. A raw program replaced at a previously settled address can be missed by prebuild admission. The first dispatch that uses the program still builds the pipeline through the regular path.
