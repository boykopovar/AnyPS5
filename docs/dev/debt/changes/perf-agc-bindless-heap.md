# libSceAgcDriver

## add Opt-in draw paths

- [Bindless image heap](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`, opt-in) - storage, nested, packed and BY tables, fetch shaders and mesh pipelines keep per-draw arrays; their T#s and S#s behind run-time addresses are refused. Exact priming can exceed the budget until idle eviction. Refused as faults (64 keep a reason): multisampled, color depth compare, unmapped surfaces, unmatched modes, and table S#s with unnormalized coords, `min`/`max` reduction, borders, `ANISO_OVERRIDE` or unsupported non-seamless cube filtering. A key outside the snapshot reads live descriptors; a dispatch storing into its table is not refused; probes in shaders without guest-memory writes reuse descriptors per block or hoisted loop. `APS5_BINDLESS_LAZY=1` reads null until missed keys resolve, over frames if the ring fills. Closes when: excluded classes work and heap is default.
