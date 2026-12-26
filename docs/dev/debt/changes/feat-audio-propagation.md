# libSceAudioPropagation

## add Functional

- [sceAudioPropagationSourceCalculateAudioPaths](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - six-ray calculation returns direct and multi-room path descriptors with a two-portal limit. Rendering two-point and portal paths remains unsupported pending console measurements of gain and delay. Zero-ray calculations write empty results and preserve existing slots. Room membership uses `0x20000`, with handle zero clearing the listener or source room. Portal room pairs use `0x10001`, and openness uses the host fixture's scalar ID `1`. Exact console ray geometry, setter behavior, openness ID, and portal material attributes remain unverified. Closes when: measured on a PS5.
