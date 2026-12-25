# libSceHmd2

## add Unknown function info

- [sceHmd2GazeGetResult and sceHmd2GazeGetResultForFoveatedRendering](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - the 16-byte gaze parameter and the result's leading size word are read with `GuestCopyIn_nid_no_patch` with the caller's errno preserved; an unreadable parameter or result answers `0x8a720008` (`PARAMETER_NULL`) without writing. Whether the console faults or returns an argument error on unmapped memory is unmeasured.
- [sceHmd2GazeGetResult and sceHmd2GazeGetResultForFoveatedRendering](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - once the handle gate answers `0x8a720003`, the invalid gaze image is written through `CopyGuestOut` over the result body (`result+4`: 0x34 bytes for the full result, 0x10 for the foveated one), so a result page that is readable but not writable answers `0x8a720008` (`PARAMETER_NULL`) without writing instead of faulting the host. That answer is a host-safety fallback; the console behaviour on an unwritable result is unmeasured.
