# libSceAudioPropagation

## add Unknown function info

- [Audio propagation ray outputs and attributes](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - PS5 13.40 probes (`0xcc80`, `0x14240`, `0xb6c0`, `0x11260`, `0x3750`, `0x47a0`, `0x56c0`) now drive the host ray outputs, generic attribute sizes, source room/flag ids, portal rows/openness and path-output validation. Unverified: ray tracing against room geometry, partial point writes for an empty scene, source ids 5/6/8/10-12, the system `0x20001` gate, and path minimum-point/capacity behavior.
