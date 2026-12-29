# libSceAgcDriver

## add Functional

- [Narrow SINT color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - 8_SINT, 16_SINT, 8_8_SINT, 16_16_SINT, 8_8_8_8_SINT (not `SWAP_ALT`) and 16_16_16_16_SINT targets take only a compressed `SINT16_ABGR` export, Mesa's export format for them. Each half is sign-extended into the `int4` output with blending dropped. A value outside -128..127 in an 8-bit target is not defined here: Mesa clamps a 32-bit source in the shader, what the CB does with the excess is not measured, and the host's attachment conversion decides. 32-bit, `FP16_ABGR`, `UINT16_ABGR` and normalized exports into these targets throw. Closes when: the out-of-range store is measured on a PS5.
