# libSceNgs2.native

## add Functional

- [NGS2 custom filter sample rate change](../../../core/libs/prx/libSceNgs2.native/src/System.cpp) (libSceNgs2.native and libSceNgs2) - `sceNgs2SystemSetSampleRate` with a different rate recomputes the coefficients of enabled custom filter modules at their next render and keeps their history. Whether the console recomputes them, and when, is not measured.
