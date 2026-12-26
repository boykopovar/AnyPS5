# libSceAudioPropagation

## add Silent stubs

- [sceAudioPropagationSystemGetRays and sceAudioPropagationSourceGetRays](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - the module at `0x47a0` and `0x3750` (module `047197064aa6ab20b27632fea16faf29a24e97f38d09dcbd7c15e6f47b0739a8`) reads the caller's count as a capacity and requires exactly `0x40` rays for a system and `6` for a source, refusing any other capacity with `0x8a700001`, then rejects any record whose descriptor is not `0x010107d7`/`0x58` with `0x8a700007`. It goes on to resolve each ray's hit against the rooms and materials; this host models no ray geometry, so the caller's records come back as they arrived and no hit is produced. A title that reads a direction from the buffer sees whatever it placed there.
