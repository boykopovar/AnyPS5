# libSceAgcDriver

## add Functional

- [Color-writing draws over a depth target with fewer samples](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - a color-writing draw under an N-sample rasterizer over a depth target of 1 < Z < N samples reads a copy expanded to N: coverage sample i < Z reads stored sample i, and each later one stored sample k for the nearest k of the draw's first Z locations on the 1/16-pixel grid, the lower k on a tie. `DB_EQAA.STATIC_ANCHOR_ASSOCIATIONS` 0 is treated as static and `MAX_ANCHOR_SAMPLES` above Z is ignored; none is measured. Depth tests and writes are described in their own entry. Depth-bounds tests, occlusion queries, alpha-to-coverage, `PS_ITER_SAMPLE`, centroid, sample, ancillary or coverage inputs, depth or sample-mask exports, overrasterization, fewer anchor samples than Z, devices that reorder the guest's samples, and a target of unknown sample locations throw. Closes when: measured on a PS5.
