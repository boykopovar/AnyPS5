# libSceAudioPropagation

## add Functional

- [sceAudioPropagationSourceCalculateAudioPaths](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - implements direct line-of-sight and BFS multi-room portal pathfinding for `rayCount == 6` using stored listener, source, room, and portal attributes (`SystemSetAttributes`, `PortalCreate`, `PortalSetAttributes`, `SourceSetAttributes`), populating both the output `AudioPath` descriptors and the source's path slots via `computePathRender`. Exact console ray-tracing reflection geometry, portal attribute IDs, and distance attenuation curves are unmeasured. Closes when: measured on a PS5.
