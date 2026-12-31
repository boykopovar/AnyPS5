# libSceAppContent

## change [sceAppContentGetAddcontInfoList]

- [sceAppContentGetAddcontInfoList](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - returning `PARAMETER` for an unwritable non-null list or hit-count output is a host-safety fallback; console behavior for those pointers is unmeasured. Concurrent memory-protection changes between the writability pre-check and `GuestCopyOut_nid_no_patch` remain unguarded.
