# libSceAgcDriver

## add Opt-in draw paths

- [Bindless on-demand tables](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`) - a table needs a key per image record and way it is read and, when read through a sampler table, a key per registered S# and sampler variant of its images. When the tables of one serve need more keys than the key table holds (1,048,576), the largest is no longer primed for the rest of its registration: a record or S# it has not installed reads null in the first draws that sample it and is installed after the miss ring reports it, and when room runs out an installed key that a draw still samples can read null once more. Closes when: the key table can hold every image record and S# of one serve.
