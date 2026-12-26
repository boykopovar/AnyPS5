# shader

## add Functional

- [GPU-only image descriptors with custom sampler borders](../../../core/shader/recompiler/Recompiler.cpp) (`APS5_BINDLESS_IMAGES=1`) - the bindless heap has no draw-local border color. A shader whose captured direct sampler reads the border color table uses the per-draw image tables instead, unless the same stage also reads a descriptor whose address is known only on the GPU: that stage stays on the heap, which refuses the sampler, and a lookup of the refused entry reports a shader fault. Closes when: one stage can bind its custom-border pairs per draw and its GPU-only pairs through the heap.

# libSceAgcDriver

## add Functional

- [Bindless descriptor heap slots](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`) - when a heap array has no free slot, the texture service evicts idle entries and waits for the GPU to finish with their slots. A draw or dispatch whose tables need more slots than the array holds is refused. Entries a served table reaches only through GPU misses are evicted after every other idle entry, but the service cannot tell which of them the batch still reads; a later lookup of an evicted one reads the null descriptor until it is resolved again. Closes when: a table that does not fit falls back to per-draw arrays and the GPU reports which entries a batch read.
