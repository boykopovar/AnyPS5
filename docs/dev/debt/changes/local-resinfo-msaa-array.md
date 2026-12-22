# shader

## change [`image_get_resinfo` on a 2D MSAA or 2D MSAA-array T#]

- [`image_get_resinfo` on a 2D MSAA or 2D MSAA-array T#](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - a 2D MSAA T# with 2, 4 or 8 fragments returns (width, height, 0, 1) under DIM 1D and 2D_MSAA, and under DIM 2D when the program only queries the image, as measured in the entry below. [ImageResinfoDimension](../../../core/libs/prx/libSceAgcDriver/tests/execution/ImageResinfoDimension.cpp) checks it through Vulkan on RDNA3 (RX 7700 XT). A direct RDNA 2D MSAA-array T# used only for dimension queries under DIM 2D_MSAA_ARRAY reports (width, height, DEPTH - BASE_ARRAY + 1, 1) from the descriptor for 2, 4 or 8 fragments. The same test checks changing slice ranges, formats and nonuniform backing memory on RX 9070 XT. Type 15 texel access, image tables and GCN arrays remain unsupported. A 16-fragment T# is still refused as an invalid descriptor.
