# libSceAgcDriver

## add Functional

- [Graphics pipelines requested at hand-over](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Pipeline.cpp) - with `APS5_HANDOVER_PIPELINES=1`, a pipelined direct draw whose graphics pipeline is missing queues its build on the prebuild pool (`RequestCachedPipeline`). These builds have no memory admission: they are bounded only by the pool's threads and 32 queued requests, not by process memory or the registration preparation budget. The attachment layout is predicted from the target's tile mode and the device; a first draw into a target that is not resident yet, or a linear target without a host import, renders in another layout, so its prebuilt pipeline stays unused in the store. Pipelined indirect draws, tessellation through geometry, mesh layer windows, stencil replay, early-test sample masks, proxied formats and deferred builds are still built at first use, counted by reason. It is off by default because no speed gain has been measured.
