# libSceAjm.native

## add Functional

- [Buffered Opus output](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) - PCM queued between jobs is emitted in whole interleaved frames, matching the initial Opus write. Console results for a capacity that ends inside a PCM frame are unmeasured.
