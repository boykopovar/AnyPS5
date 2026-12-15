# libSceAudioPropagation

## add Unknown function info

- [Audio propagation rays, attributes, paths and list queries](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - Unverified: ray tracing against room geometry, `PathGetNumPoints` capacity (native 3; host stored point count), applying attributes 10/11/12 to the DSP, using the id 8 portal list in calculations (console crashed on a valid list; host stores it), active id 6 gate and `flags=1` GPU `SystemCreate`, misaligned CPU pointers (host throws), `0x20001` effect, attenuation for portal/filtered paths beyond `1/length`, and unmapped-pointer fallbacks for the list queries. From PS5 13.40 probes and disassembly: ray/attribute/path/QueryInfo outputs, `ResetAttributes` id 10 fill, `PortalCreate` rows/errors, material/source/room/portal limits (32 rooms/portals) and reuse, create/destroy errors, and the four NID list exports for sources, materials, portals and rooms.
