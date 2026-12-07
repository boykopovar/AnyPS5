# libSceVideoOut

## add Silent stubs

- [sceVideoOutAddBuffer4k2kPrivilege, sceVideoOutAddBufferAnisoPrivilege, sceVideoOutAddBufferYccPrivilege, sceVideoOutAddS3dHmdPrivilege, sceVideoOutDebugAddVrrPrivilege](../../../core/libs/prx/libSceVideoOut/InventoryExports.cpp) (libSceVideoOut) - return 0 without reading any argument, following sceVideoOutAddBufferHdrPrivilege and sceVideoOutAddVrrStatusFlagsPrivilege. All five are parameterless privilege grants that unlock a buffer or VRR capability for the calling process; the host output accepts those buffer types and VRR states unconditionally, so granting the privilege is a no-op. The console's answers are unmeasured
