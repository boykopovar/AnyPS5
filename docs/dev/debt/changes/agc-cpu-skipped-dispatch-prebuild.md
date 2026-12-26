# libSceAgcDriver

## add Functional

- [Skipped CPU-resolved dispatch prebuilds](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/SkippedDispatchCapture.cpp) (libSceAgcDriver) - with `APS5_NO_GPU_INDIRECT`, captures of an empty dispatch refuse pending GPU writes and reads that need preparation, wait points or split calls. A capture whose program needs converted samples, layer-row samples or, with the bindless heap, a second plan for a custom border sampler is refused and does not record the need, so those programs are not prebuilt. A raw program replaced at a previously settled address can be missed by prebuild admission. The first dispatch that uses such a program builds the pipeline through the regular path. Its pipelines count towards the limit per run of the GPU argument path. The byte budget of captures in flight counts copied code, header, user data, captured regions and each guest page before its allocation, not the resource snapshot a queued job keeps.
