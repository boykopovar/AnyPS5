# libSceAgcDriver

## add Functional

- [Indexed draws past MAX_SIZE](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) do not read index 0 there in every path ([Mesa 26.2.2 RADV](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/amd/vulkan/radv_cmd_buffer.c#L11354-L11360)): DRAW_INDEX_2 and DRAW_INDEX_OFFSET_2 through the mesh path (mesh, NGG and geometry stages), tessellation followed by a geometry stage, tessellation draws whose INDEX_COUNT leaves a partial patch, and indirect records read on the CPU drop the indices past MAX_SIZE or INDEX_BUFFER_SIZE, and indirect draws left to the GPU are not zero-padded. A direct draw that needs more than 64 MiB of zero-padded indices throws. Not measured on a console.
