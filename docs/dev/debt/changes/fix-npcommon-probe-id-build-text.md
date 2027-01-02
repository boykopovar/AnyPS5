# libSceNpCommon

## add Unknown function info

- [NpTitleId and NpCommId Build text](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) - console results for unmapped, null, or unreadable pointers were not measured. As a host-safety fallback, `NpTitleId::Build` and `NpCommId::Build` clear the caller's buffer in 256-byte blocks through checked guest writes, copy the id bytes in with `GuestCopyIn_nid_no_patch`, and write the id through a checked guest write (`NpCommId::Build` via `sceNpUtilBuildTitleId`), with `errno` preserved. An unreadable id object or unwritable buffer returns `0x80550601`, the error `sceNpUtilBuildTitleId` returns for an unwritable title id.
