# shader

## add Functional

- [NaN exports to normalized targets](../../../core/shader/recompiler/Optimization/src/NanPayloadEliminator.cpp) (shader recompiler) - a pixel shader whose color exports all go to UNORM, SRGB or SNORM targets exports a NaN with the device's sign and payload instead of the guest's. Direct3D 11.3 converts a NaN to 0 for these formats, Vulkan 1.4 does not say what a device stores, and the console's color block is not measured. The guest's NaN stays when an export goes to another format, with alpha-to-coverage, dual-source blending, a blend, merge or copy the pixel shader does itself, and when the value is also stored, compared or used as an integer. Compared on llvmpipe and an NVIDIA RTX 5070 Ti (red channel): every sign and payload gives the same texel, 0 in UNORM and SRGB on the latter.
