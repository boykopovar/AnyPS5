# libSceAudioPropagation

## add Functional

- [sceAudioPropagationSourceCalculateAudioPaths](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - implements direct line-of-sight and multi-room pathfinding for `rayCount == 6` using stored listener, source, room, and portal attributes, with a two-portal limit. Direct paths use the existing ambisonic gain and delay model without a material filter. Portal paths carry `PathPortal` and retain the renderer's unmeasured-path error. Exact console ray-tracing geometry, portal attribute IDs, and direct-path delay and attenuation are unmeasured. Closes when: measured on a PS5.
