# libSceAmpr

## remove [sceAmprAmmSetPageTablePoolOccupancyNotificationThreshold]

# libkernel

## add Unknown function info

- [sceKernelMapperSetPageTablePoolOccupancyNotificationThreshold and sceAmprAmmSetPageTablePoolOccupancyNotificationThreshold](../../../core/libs/prx/libkernel/SysExports.Mapper.cpp) (libkernel, libkernel_sys, libkernel_web and libSceAmpr) - only the argument check is done: 0 to 9827 returns 0, anything else returns `SCE_KERNEL_ERROR_EINVAL` and sets errno to `EINVAL`, as both exports answered in a title process (AC Mirage, PPSA07231, firmware 14.42), reached by ptrace injection. Whether the limit of 9827 differs per title or firmware is unmeasured. The threshold is not stored and no occupancy notification is ever delivered; how the console delivers one is unknown

# libkernel_sys

## remove `sceKernelMapperSetPageTablePoolOccupancyNotificationThreshold`
