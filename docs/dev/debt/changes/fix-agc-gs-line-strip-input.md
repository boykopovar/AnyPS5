# libSceAgcDriver

## add Functional

- [Line-strip geometry input](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - a geometry program with `VGT_PRIMITIVE_TYPE` 3 (line strip) assembles two-vertex inputs with a one-vertex step, like triangle strips and fans, instead of throwing `unsupported geometry input or output assembly`. Output sizing, amplification and mesh export follow the existing point, line and triangle output paths. Console line-strip input adjacency and restart under GS are not measured. PPSA38500 reaches this routing with `VGT_SHADER_STAGES_EN=0x2030` and triangle-strip output.
