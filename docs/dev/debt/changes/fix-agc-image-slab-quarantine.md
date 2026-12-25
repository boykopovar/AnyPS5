# libSceAgcDriver

## add Functional

- [Image slab release quarantine](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BufferPool.cpp) (libSceAgcDriver) - with `APS5_IMAGE_SLABS`, a released slab range stays occupied, and its block allocated, until the device's recorder has finished the batch after the newest one submitted at the release. This guards against an image destroyed while a submitted batch still writes it, the likely cause of the device losses in #22216. The early-destroying owner is not found. Work submitted outside that recorder (other queues or recorders) is not covered. A pool no recorder is attached to releases at once. Held ranges wait for the next finished batch, the recorder's teardown, or the 256 MiB bound, past which the oldest are reused at once; device memory exhaustion that the trim and cache release do not relieve reuses them all. Not verified on NVIDIA. Closes when: the early-destroy owner is found and image slabs run on NVIDIA without a device loss.
