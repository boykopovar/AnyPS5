# libSceAgcDriver

## add Functional

- [Stencil writes from color-writing draws over a depth target with fewer samples](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (AGC driver) - such a draw, or a stencil clear, writes stencil at N samples into the expanded copy, and after the pass stored sample i takes the stencil of coverage sample i. Coverage samples Z..N-1 keep their own stencil within the draw and are dropped after it; which coverage samples update a stored sample on a PS5 is not measured. Depth tests and writes are described in their own entry. Depth-bounds tests and stored samples rendered at locations that vary between pixels throw. Closes when: measured on a PS5.
