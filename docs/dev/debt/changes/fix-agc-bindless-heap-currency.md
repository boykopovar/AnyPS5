# libSceAgcDriver

## add Opt-in draw paths

- [Bindless heap entry currency](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BindlessResolvers.cpp) (`APS5_BINDLESS_IMAGES=1`) - a depth surface replaced at an entry's address is seen only once the old surface's texture is released. A refusal not fixed by its T# is retried only on a mapping or depth-surface change; with `APS5_BINDLESS_LAZY=1` a T# one access refused stays refused for a later access of the key in that frame (`agc_driver_image_table_conversion_unorm` fails with both switches set). A heap dispatch reads its table through buffer device addresses, so its build host-imports every importable guest allocation, also ones no table points into; the cost is not measured. Closes when: a depth-surface replacement at an entry's address re-proves it, a refusal is retried when anything it depends on changes, and heap dispatches import only the allocations their tables reach.
