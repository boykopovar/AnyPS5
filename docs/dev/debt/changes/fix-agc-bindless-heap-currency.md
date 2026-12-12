# libSceAgcDriver

## add Opt-in draw paths

- [Bindless heap entry currency](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BindlessResolvers.cpp) (`APS5_BINDLESS_IMAGES=1`) - an entry is re-proved when a depth surface comes or goes at its base address or pending image-store results appear inside its surface; a depth surface replaced at the same address is seen only once the old surface's texture is released. A heap dispatch reads its table through buffer device addresses, so its build host-imports every importable guest allocation, also ones no table points into; the cost is not measured. Closes when: a depth-surface replacement at an entry's address re-proves it, and heap dispatches import only the allocations their tables reach.
