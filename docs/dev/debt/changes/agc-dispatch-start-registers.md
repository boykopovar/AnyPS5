# libSceAgcDriver

## add Functional

- [Dispatch start registers](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Dispatch/Dispatch.cpp) (libSceAgcDriver) - a direct or indirect dispatch whose initiator leaves `FORCE_START_AT_000` clear while `COMPUTE_START_X`, `COMPUTE_START_Y` or `COMPUTE_START_Z` is non-zero throws. RADV (`src/amd/vulkan/radv_cmd_buffer.c`) programs such a direct dispatch with the first group in these registers and end values, not counts, in the packet. Zero or unwritten registers, and a set `FORCE_START_AT_000`, start at group 0.
