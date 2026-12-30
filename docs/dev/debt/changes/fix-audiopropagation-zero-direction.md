# libSceAudioPropagation

## add Functional

- [Source direction of length 0](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - `sceAudioPropagationSourceSetAttributes` id 1 with a vector shorter than 2^-23 is stored without being normalized, as `sceAudioPropagationSystemGetRays` does with its rays, and the source then plays with the cone's inner gain in every direction. What the console stores and plays for it is not measured. Closes when: measured on a PS5
