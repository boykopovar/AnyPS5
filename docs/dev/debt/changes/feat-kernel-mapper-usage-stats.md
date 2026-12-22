# libSceAmpr

## change [sceAmprAmmGetUsageStatsData]

- [sceAmprAmmGetUsageStatsData](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) fills the caller-sized 24-byte statistics structure with 512 page-table pool entries, no allocated entries, a zero high watermark and ring idle flags 0x7, the constants of [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/main/src/libs/libAmpr.cpp); they are not measured on a console, and the real call is a pass-through to `sceKernelMapperGetUsageStatsData` per [drakmor/ampr_emu](https://github.com/drakmor/ampr_emu/blob/main/src/ampr_emu_amm.cpp). The kernel-side counterpart now fills the same structure with the same constants; both remain unmeasured on a console.

# libkernel_sys

## remove | `sceKernelMapperGetUsageStatsData` | `CEbYeyYuiPQ` |

## add Functional

- [sceKernelMapperGetUsageStatsData](../../../core/libs/prx/libkernel_sys/AdditionalExports.cpp) (libkernel_sys) - fills the caller-sized 24-byte usage statistics structure with 512 page-table pool entries, no allocated entries, a zero high watermark and ring idle flags 0x7, matching `sceAmprAmmGetUsageStatsData`; the constants and the caller-sized layout are not measured on a console. A null output returns `SCE_KERNEL_ERROR_EINVAL`, an oversized requested size returns `SCE_KERNEL_ERROR_EINVAL`, and unreadable or unwritable guest memory returns `SCE_KERNEL_ERROR_EFAULT`.
