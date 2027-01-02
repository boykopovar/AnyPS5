# libSceAgcDriver

## add Functional

- [Multisampled color targets under shader buffer stores](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a guest buffer the shader stores to (a load beside the store or an atomic counts too) claims every host-only multisampled color target whose color plane or EQAA FMASK its descriptor range overlaps, even in part, once the draw or dispatch holds the device lock and none of its other guest buffers is refused. The guard then retires the target, as after a storage image store. The descriptor range is not the bytes the shader stores to: a target the title still sampled afterwards would lose its samples, also when an indirect dispatch has no workgroups, and bytes the shader leaves alone or loads are what guest memory held before the target. A buffer that is only read, has no access flags, reaches a target only at its DCC, CMASK or compressed FMASK, or a one-fragment target's FMASK, or overlaps the draw's own attachment is still refused.

## change [Shader buffer access to native multisample targets]

- [Shader buffer access to native multisample targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) - Shader buffer descriptors retain the existing native color/depth guest-access refusal during preparation, completion and binding, including cached bindings and moved draw ranges, except that a buffer the shader stores to claims the color targets under it (see "Multisampled color targets under shader buffer stores"). The check covers logical descriptor ranges, not larger import windows; dynamically addressed BDA heaps and vertex/index input snapshots remain outside this check. Native MSAA buffer publication and console equivalence remain unimplemented or unmeasured.
