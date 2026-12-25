# libSceAgcDriver

## add Functional

- [Bindless sampler table entries](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`) - an image and an S# read from a sampler table have separate entries, so the service cannot tell whether a served table reads an S# it does not register once the entry exists. When no other entry outside the tables being served is left, as many such entries as the serve needs are evicted even if the batch still reads them, and read the null descriptor until they are missed and resolved again. So are registered S#s in variants that none of the table's images has and, when an image changes its variant, entries missed by a shader. An S# entry stays after the last image of its sampler variant is gone, until the key table or the sampler array fills: memory pressure and unmapping release images only. Closes when: the GPU reports which entries a batch read, and S# entries are released with the last image of their variant.
