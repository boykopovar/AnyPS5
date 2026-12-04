# libSceAgcDriver

## add Functional

- [Summary submits and GPU-write waits](../../../core/libs/prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp) (libSceAgcDriver) - `submits` counts only `Recorder::Submit`; the presentation's submit, the buffer settle submits and the graphics submits of `Resources.cpp` are not counted. A submit takes the innermost cause site on its thread; one with none, such as the recorder's own submit for a CPU access, the submit at a flip packet, a suspend point, a deferred interrupt or the presenter, counts as `other`. A label commit both past its deadline and at the batch cap counts as `label_deadline`; a flush between packets checks the cap only when no label is due. `gpu_write_waits` counts unlocked hook waits only; a wait that keeps the GPU mutex (`APS5_HOOK_LOCKED_WAIT`, a nested hook, no timeline semaphore) is not counted. Closes when: every `vkQueueSubmit` and every wait for a GPU write needed by a CPU access has a cause.
