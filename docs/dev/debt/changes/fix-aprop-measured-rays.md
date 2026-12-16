# libSceAudioPropagation

## add Unknown function info

- [Audio propagation rays, attributes, paths, render and lists](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - Unverified: room-geometry ray tracing, attributes 10/11/12 in the DSP, using the id 8 portal list (console faults on a valid list; host stores it), active id 6 gate, `0x20001` effect, portal attenuation beyond `1/length`, active-path DSP content outside format 0/1024-sample frames, and unmapped-pointer list fallbacks. A full GPU pointer in `flags=1` `SystemCreate` faults the console payload, so the host rejects it safely while matching measured query sizes/validation errors. From PS5 13.40 probes/disassembly: QueryInfo/ray/path/attribute outputs, `PathGetNumPoints` capacity and `SourceRender` format/errors/order/side effects, `ResetAttributes` id 10, `PortalCreate` rows, slot limits/reuse, create/destroy errors, `SystemQueryMemory` sizes and four NID list exports.
