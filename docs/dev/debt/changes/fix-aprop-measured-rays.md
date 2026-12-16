# libSceAudioPropagation

## add Unknown function info

- [Audio propagation rays, attributes, paths, render and lists](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - attr 10 is validated but ignored: probe 36 measured default table silence and material-table changes; firmware maps per-path direction, delay, gain, kind and material handles, but full DSP semantics are unmeasured (probe 37 pending console access). attr 11 render is measured; attr 12 filtering follows firmware 0x4a0 (unmeasured on console). Gate 0x20001 has no measured render effect; id 6 rejects flags without 0x21. Valid enabled id 8 list, flags=1 GPU create and unmapped pointers crash natively (host-safe); room references stay stale after destroy; portal transform table unverified. Measured 13.40: QueryInfo/ray/attr/PathGetNumPoints/SourceRender formats-frames-paths/attr11-12/gate-id6/ResetAttributes/slots-lists and SourceCalculateAudioPaths geometry-errors.
