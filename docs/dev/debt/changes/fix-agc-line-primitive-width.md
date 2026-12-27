# libSceAgcDriver

## add Functional

- [Width of drawn lines](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Pipeline.cpp) (AGC driver) - line lists, line strips and geometry shader lines whose `PA_SU_LINE_CNTL.WIDTH / 8` is a width the device cannot draw use the nearest width it can draw, one pixel without `wideLines`; the first such line prints a message. The width of a line on a console is not measured. Closes when: measured on a PS5

## change [Line-strip geometry output]

- [Line-strip geometry output](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - a geometry program with `VGT_GS_OUT_PRIM_TYPE = 1` (line strip) runs as a mesh shader with `OutputLinesEXT`: each primitive export is one line whose two vertex indices are packed like the three of a triangle, as Mesa's NGG lowering exports line strips (`ac_nir_lower_ngg_gs.c`), and each input primitive gets `VGT_GS_MAX_VERT_OUT - 1` lines where a triangle strip gets `- 2` triangles. A subgroup gets at least `GE_MAX_OUTPUT_PER_SUBGROUP` line slots; whether the console does the same is unmeasured. A fast-launch subgroup takes its line count from `GE_NGG_SUBGRP_CNTL.PRIM_AMP_FACTOR`. Line output counts as lines for polygon offset decode. The lines use Vulkan default rasterization; console line rules are not measured. Their width: see "Width of drawn lines".
