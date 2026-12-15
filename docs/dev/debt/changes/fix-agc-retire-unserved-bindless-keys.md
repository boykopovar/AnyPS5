# libSceAgcDriver

## add Opt-in draw paths

- [Bindless on-demand tables](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`) - a key holds one image record read one way with one sampler, so a table read through a sampler table needs a key per record and sampler. When the tables of one serve need more keys than the key table holds (1,048,576), the largest is no longer primed for the rest of its registration: a record it has not installed reads null in the first draws that sample it and is installed after the miss ring reports it, and when room runs out an installed key that a draw still samples can read null once more. Closes when: images and samplers are looked up separately, so that every served table fits.
