# libSceHmd2

## add Unknown function info

- [sceHmd2GazeGetResult and sceHmd2GazeGetResultForFoveatedRendering](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - the 16-byte gaze parameter and the result's leading size word are read with `GuestCopyIn_nid_no_patch` with the caller's errno preserved; an unreadable parameter or result answers `0x8a720008` (`PARAMETER_NULL`) without writing. Whether the console faults or returns an argument error on unmapped memory is unmeasured.
- [sceHmd2GazeGetResult and sceHmd2GazeGetResultForFoveatedRendering](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - once the handle gate answers `0x8a720003`, the invalid gaze is stored into the guest result with raw host stores, so a readable but unwritable result page faults the host. The console's answer on unwritable memory is unmeasured.
