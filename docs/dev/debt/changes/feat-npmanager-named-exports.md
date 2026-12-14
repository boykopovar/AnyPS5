# libSceNpManager

## change [Older callable NIDs]

- [Older callable NIDs](../../../core/libs/prx/libSceNpManager/Export.cpp): `70N4VzVCpQg` and `tmnDjDmI3AI` have unverified names, signatures and behavior. These are throwing import-resolution placeholders; no functionality is implemented. No matching NIDs were found in the later module inventory. Of the seven older callable NIDs, six use the primary logical-library qualifier and one uses ForSys; qualified guest resolution is unverified. The other five are the `sceNpTpip` exports in the named-exports entry below.

## add Unknown function info

- [sceNpTpipAbortRequest, sceNpTpipCreateRequest, sceNpTpipDeleteRequest, sceNpTpipCheckPlus and sceNpTpipCheckPremium](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - these five older NIDs and eleven NID-only rows in the additional-exports table (`sceNpTpipSetCommerceDialogPremiumResult`, `sceNpTpipSetPrimaryDeviceAccountIdList`, `sceNpManagerSdkUtilConvertOldAuthServerError`, three `sceNpPush2` context and data-type calls, `service_client::WaitEventFlag`, `NpHttpClient::CloseAllIdleConnections`, the `NpTicket` allocator constructors and `NpHttpTrans` C1) are named by NID hash only, not by an ABI source. Only the C++ manglings fix parameter types; return types and the C names' parameters are unknown. All are declared without parameters and throw through `NotImplemented_nid_no_patch`: no existing model covers the Tpip requests, the Push2 context ids or data types, or what the `NpTicket` allocator constructor writes. 104 additional exports stay NID-only.

## change `zLktx8v2g+Y`

| `sceNpTpipSetCommerceDialogPremiumResult` | `zLktx8v2g+Y` |

## change `LpAjW2-Kc14`

| `sceNpTpipSetPrimaryDeviceAccountIdList` | `LpAjW2-Kc14` |

## change `+JmXFo3Jh6g`

| `sceNpManagerSdkUtilConvertOldAuthServerError` | `+JmXFo3Jh6g` |

## change `+pfQKES7Ghc`

| `sceNpPush2UnsetDataType` | `+pfQKES7Ghc` |

## change `6ijl2h7IowA`

| `sceNpPush2SetPushContextId` | `6ijl2h7IowA` |

## change `3ikctjJYPtk`

| `sceNpPush2UnsetPushContextId` | `3ikctjJYPtk` |

## change `+RtbJcybMNk`

| `_ZN3sce2np3ipc14service_client13WaitEventFlagEijmjPmj` | `+RtbJcybMNk` |

## change `VGkLQcESh5k`

| `_ZN3sce2np12NpHttpClient23CloseAllIdleConnectionsEv` | `VGkLQcESh5k` |

## change `HZg8fgworHI`

| `_ZN3sce2np8NpTicketC2EP16SceNpAllocatorEx` | `HZg8fgworHI` |

## change `glO5Roao0-0`

| `_ZN3sce2np8NpTicketC1EP16SceNpAllocatorEx` | `glO5Roao0-0` |

## change `K2pL81xeJA0`

| `_ZN3sce2np11NpHttpTransC1EP16SceNpAllocatorEx` | `K2pL81xeJA0` |
