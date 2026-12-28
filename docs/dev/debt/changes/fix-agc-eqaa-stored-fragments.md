# libSceAgcDriver

## add Functional

- [Color targets that store fewer samples than the rasterizer has](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - a color target with 1 < F < S fragments and no `COMPRESSION`, `FAST_CLEAR` or `DCC_ENABLE` is drawn, sampled and resolved as an F-sample target at the first F coverage locations, together with a depth target of F samples or none. Taking coverage samples 0 to F-1 as the stored ones is an assumption. A pixel covered only by later samples is not drawn. Targets of one draw with different counts, depth with another count, and the cases that depth targets with fewer samples refuse throw. Closes when: measured on a PS5.
