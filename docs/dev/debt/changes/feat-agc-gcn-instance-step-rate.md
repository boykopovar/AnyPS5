# libSceAgcDriver

## add Functional

- [PS4 (GCN) vertex instance step rates](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver, PS4) - not checked on a console. A plain vertex program whose `SPI_SHADER_PGM_RSRC1_VS.VGPR_COMP_CNT` loads v1 gets the instance index divided by `VGT_INSTANCE_STEP_RATE_0` (1 when unset), and v2 and v3 the instance index, as the vertex case of `EmitPrologue` in [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/a26cac679b3f95fee5b591689adec9e53b62adfb/src/shader_recompiler/frontend/translate/translate.cpp) sets v1 and v3. A step rate of 0 throws: shadPS4 writes 0 to v1 then, which no measurement confirms. A `VGT_INSTANCE_STEP_RATE_1` other than 1 throws when v2 is loaded: shadPS4 divides the instance index by it, but what a plain vertex program receives in v2 is not confirmed here. No title is known to set either rate.
