# shader

## add Functional

- [v_interp_p1_f32 and v_interp_p2_f32 at round to nearest even](../../../core/shader/recompiler/Translation/src/AttributeInstructions.cpp) without host interpolation (with fragment shader barycentrics or their emulation) leave f32 denormals to the driver, as `v_mad_f32` does: in f32 denormal modes 1, 2 and 3 a denormal delta, coordinate or P0, a tiny product and a denormal result are kept where RDNA1 (gfx1010) flushes them to a zero of their sign in every f32 denormal mode. [PixelInterpDirectedRounding.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/PixelInterpDirectedRounding.cpp) runs round to nearest even in f32 denormal mode 3 too and checks only the NaN results of these instructions there. The PS5's gfx1013 is not measured.
