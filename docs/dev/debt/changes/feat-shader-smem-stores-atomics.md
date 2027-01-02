# shader

## add Functional

- [Scalar memory atomics](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp) run in one invocation per guest wave, and a pixel shader elects it among the lanes that are not helpers; neither is measured on gfx1013. They are refused when the host subgroup cannot hold the guest wave outside a spanned wave or a compute wave that keeps its lanes across narrower subgroups, and in hull shaders, whose lane id is the control point and repeats per patch. X2 atomics require `shaderBufferInt64Atomics`.
