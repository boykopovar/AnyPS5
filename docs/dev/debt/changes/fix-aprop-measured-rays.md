# libSceAudioPropagation

## add Unknown function info

- [Audio propagation rays, attributes and path queries](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - PS5 13.40 probes (`0xcc80`, `0x14240`, `0xb6c0`, `0x11260`, `0x3750`, `0x47a0`, `0x3b50`, `0x56c0`) now drive the host ray outputs, generic attribute sizes, source room/flag ids, portal rows/openness, `SourceQueryAudioPaths` path-count/handle output, path-output validation and the `options.flags` bit 4 gate for `SystemSetAttributes 0x20001`. Unverified: ray tracing against room geometry, partial point writes for an empty scene, `SourceSetAudioPath` minimum-point/capacity rules, the effect of `0x20001`, and source ids 5/6/8/10-12.
