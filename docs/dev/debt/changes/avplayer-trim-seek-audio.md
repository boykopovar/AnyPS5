# libSceAvPlayer

## add Functional

- [Audio on seek](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) - decoded PCM whose frame straddles the seek target starts at the first sample on or after that target, using the library's millisecond time base. Sample-level console seek behavior and rounding are unmeasured.
