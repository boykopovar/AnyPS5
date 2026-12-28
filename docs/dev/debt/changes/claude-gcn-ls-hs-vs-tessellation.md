# shader

## add Functional

- [PS4 (GCN) on-chip tessellation](../../../core/shader/recompiler/Optimization/src/TessellationLowering.cpp) (shader recompiler, PS4) - not measured on a console. On-chip draws compile the title's tessellation constant buffer into their hull and domain stages and skip the draw caches. With `OC_LDS_EN` clear, hull LDS writes and domain LDS reads at or above `hs_output_base` go through the off-chip ring lowering at that offset less `hs_output_base`. A hull with `hs_output_base` 0 is taken as pass-through and copies `ls_stride` bytes of its input control point to its output; one with another output stride or control point count throws, as does an on-chip LDS address that reads another constant buffer or none. Routing 0x45 and 0x145 uses the off-chip ring lowering. A hull with no LDS access copies nothing, so a domain shader reading its control points is refused at the stage interface check, though with `hs_output_base` 0 the console reads the local shader's points.

# libSceAgcDriver

## add Functional

- [PS4 (GCN) tessellation routing](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver, PS4) - not measured on a console. LS, HS, ES and GS routing, `SPI_SHADER_PGM_RSRC2_HS.TG_SIZE_EN`, domain stream-out (`SPI_SHADER_PGM_RSRC2_VS.SO_EN` or `SO_BASE*_EN`) and a local shader that loads v2 with `VGT_INSTANCE_STEP_RATE_0`, or v3 with `VGT_INSTANCE_STEP_RATE_1`, other than 1 throw: whether v3 holds the step rate 1 instance or the raw InstanceID is not known, and the two agree only at rate 1. `DYNAMIC_HS` and the `VGT_TF_PARAM` fields `NUM_DS_WAVES_PER_SIMD` and `RDREQ_POLICY` are taken as scheduling and cache hints with no effect on the result.
