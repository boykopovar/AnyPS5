# libSceAgcDriver

## add Functional

- [Depth tests and writes from color-writing draws over a depth target with fewer samples](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - with `DB_EQAA.INTERPOLATE_COMP_Z` set and `INTERPOLATE_SRC_Z` clear, such a draw tests and writes depth in the copy expanded to N samples, each coverage sample at the location of the stored sample it reads, and after the pass stored sample i takes the depth of coverage sample i. That `INTERPOLATE_COMP_Z` means this, and which coverage samples update a stored sample, is not measured on a PS5. Gran Turismo 7 (PPSA01317) draws this way with 2 depth samples under 4. Depth-bounds tests, a depth test with other `DB_EQAA` interpolation bits, stored samples rendered at locations that vary between pixels when depth or stencil is written, and a pipeline that cannot place its samples at custom locations throw. Closes when: measured on a PS5.
