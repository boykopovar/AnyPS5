# libSceAjm.native

## remove [sceAjmInstanceCreate, sceAjmInstanceDestroy]

## change [sceAjmInstanceCreate guest output]

- [sceAjmInstanceCreate guest output](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - returning SCE_AJM_ERROR_INVALID_PARAMETER with caller errno preserved for an unwritable instance pointer via GuestCopyOut_nid_no_patch is a host-safety fallback; whether the console faults or returns an argument error on unmapped memory is unmeasured. A rejected copy happens before the instance is inserted or the slot counter advanced, so the instance table and slot allocation are unchanged. GuestCopyOut_nid_no_patch can modify a writable prefix before returning false, so the output may be partially written; the console's driver instance state after such a fault is unmeasured.

## change [AJM instance contexts]

- [AJM instance contexts](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - context validation and ownership on instance and module calls follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/0614ce324be092791b758d79f93d9f1ca5b10a81/src/core/libraries/ajm/ajm.cpp) (PS4), not PS5 measurements, and run under the AJM lock with initialization. Rejected creation leaves the output untouched and rejected destruction preserves the owner's instance; an unknown instance returns `0x80930003` as in shadPS4, while [fpPS4](https://github.com/red-prig/fpPS4/blob/04cefd43e6fddd1ab033e7980cd356d14c964905/src/ajm/ps4_libsceajm.pas) and [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/5e837a9beac82c031868eaad9348d6a48245fb99/src/libs/ajm.cpp) return 0 and Kyty checks no context. IDs remain globally allocated. Finalization still does not invalidate contexts or release instances; batch jobs still look up instances globally without checking their context.
