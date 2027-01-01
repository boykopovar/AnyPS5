# libSceAgcDriver

## add Unknown function info

- [Pixel scratch wave offset register](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderInputState.cpp) (libSceAgcDriver) - its position follows Mesa's RADV: user SGPRs, PRIM_MASK, LOAD_COLLISION_WAVEID, LOAD_PROVOKING_VTX, then the offset. It has not been measured on a console. With WAVE_CNT_EN or LOAD_INTRAWAVE_COLLISION set the position is unknown, and the register keeps its previous unset value.