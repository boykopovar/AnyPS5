# libSceAgcDriver

## add Opt-in draw paths

- [Bindless heap table reads](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BindlessResolvers.cpp) (`APS5_BINDLESS_IMAGES=1`) - a heap dispatch reads its table through buffer device addresses, so its build host-imports every importable guest allocation, also ones no table points into; the cost is unmeasured. Closes when: heap dispatches import only the allocations their tables reach.
