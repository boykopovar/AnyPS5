# shader

## remove [Captured shader target robustness]

## change [Shader request captures]

- [Shader request captures](../../../core/shader/recompiler/ControlFlow/src/RequestSerializer.cpp) - format 66 preserves the buffer robustness, memory barrier, mesh window/inline, host f16 NaN and converted/layer-row sampling options. Earlier upstream captures omit these options and restore their false defaults; their original values cannot be recovered from the blob alone. Captures written before field 27847 also omit `pixelWave32Subgroups` and `spannedShuffleThroughMemory` and restore their false defaults. Captures written before field 35378 also omit `barycentricBuiltinsReadFragCoord`, `nullDescriptor`, `float16FusedFma`, `spannedUnreachableStays`, `spannedUnreachableVerify`, `twoLaneSpanReadInline`, `laneReadShuffle`, `runtimeBufferDescriptors`, `allowBdaLookupUnroll`, `inlineNanRepairs` and `storageReadFormats` and restore their defaults. `descriptorLimits` is recorded only with run-time descriptor or graphics fields, so a replay with the bindless heap alone does not refuse a layout that exceeds the capture device's limits. Upstream format 64 stores driver-derived split state and remains readable. Earlier draft captures from this branch also used the number 64 for a different layout. Some byte sequences fit both layouts, so replay those draft captures with their original build.
