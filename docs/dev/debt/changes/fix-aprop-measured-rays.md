# libSceAudioPropagation

## add Unknown function info

- [Audio propagation](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - attr 10 is validated but ignored: probe 36 measured default-table silence and material-table changes; firmware exposes per-path direction, delay, gain, kind and two materials, but DSP semantics are unmeasured (probe 37 blocked). attr 11 render is measured and uses standard ACN/SN3D spherical harmonics and equal-power 7.1 panning; attr 12 filtering is three normalized biquads from firmware contract (unmeasured). Gate 0x20001 has no measured render effect; id 6 rejects flags without 0x21. Native faults: enabled id 8 list, flags=1 GPU create, unmapped pointers (host-safe); room references stay stale; portal rows measured, 32-slot transform table unverified. Measured 13.40: QueryInfo/ray/attr, PathGetNumPoints, SourceRender formats/frames/paths, attr11, attr12 validation, gate-id6, ResetAttributes, lists and path calculation.
