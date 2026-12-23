# libSceUgcServiceS3

## change [sceUgcServiceS3CreateRequest, sceUgcServiceS3CancelRequest, sceUgcServiceS3UploadFileWithGmsResponse, sceUgcServiceS3DownloadFileWithGmsResponse, sceUgcServiceS3Unknown01 and sceUgcServiceS3Unknown02 to sceUgcServiceS3Unknown09]

- [sceUgcServiceS3CreateRequest, sceUgcServiceS3CancelRequest, sceUgcServiceS3UploadFileWithGmsResponse, sceUgcServiceS3DownloadFileWithGmsResponse, sceUgcServiceS3Unknown01 and sceUgcServiceS3Unknown03 through sceUgcServiceS3Unknown09, plus sceUgcServiceS3DeleteRequest](../../../core/libs/prx/libSceUgcServiceS3/Export.cpp) (libSceUgcServiceS3) - only the answer before the module's client object exists is implemented, from firmware 13.42's disassembly, not measured on a console. The object pointer starts zeroed and only `sceUgcServiceS3Unknown00` stores one, which still throws here, so no object ever exists. Without it `sceUgcServiceS3Unknown01` returns 0 and the other twelve return `0x81b70002` before reading any argument; `sceUgcServiceS3DeleteRequest` (formerly `sceUgcServiceS3Unknown02`, NID `6MeapakWJb8`) is one of those twelve.

# libSceVcodec

## change [libSceVcodecUnknown_Ipf4PM5PIHE_nid_no_patch]

- [sceVcodecGetHwBudgetSize](../../../core/libs/prx/libSceVcodec/Export.cpp) (libSceVcodec) - returning ErrorInvalidArgument (0x80bf0001) for unmapped result or config pointers via GuestCopyIn/Out_nid_no_patch is a host-safety fallback preserving host errno; console behavior on unmapped memory is unmeasured.

# libSceVideoOut

## change `F3cj7Bea07w`

| `sceVideoOutDebugReadCrc2` | `F3cj7Bea07w` |

