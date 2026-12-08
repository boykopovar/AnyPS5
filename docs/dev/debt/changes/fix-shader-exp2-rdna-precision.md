# libSceAgcDriver

## add Functional

- [Float32Exp2Probe](../../../core/libs/prx/libSceAgcDriver/Execution/src/Float32Exp2Probe.cpp) (libSceAgcDriver) - the f32 exp2 startup probe uses its own buffers, command pool and fence instead of the live recorder. On M1/MoltenVK, dispatching through the recorder at startup made the next copy's label visible while 64 to 2752 of the 262144 copied bytes were still not visible (`agc_driver_label_after_import_copy`). Which recorder state causes this is unknown.
- [Float32Exp2Probe](../../../core/libs/prx/libSceAgcDriver/Execution/src/Float32Exp2Probe.cpp) (libSceAgcDriver) - when the f32 exp2 startup probe fence is not signaled within 10 seconds, the probe logs a warning, uses the range-reduced exp2 and leaks its buffers, descriptor pool, pipeline, command pool and fence, because the GPU may still write them and `vkQueueWaitIdle` can hang. The validation layer then reports these objects at `vkDestroyDevice`, and a probe that never finishes can still stall a later device replacement that waits for the old device to go idle.
