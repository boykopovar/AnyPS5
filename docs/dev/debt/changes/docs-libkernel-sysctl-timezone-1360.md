# libkernel

## change [vm.loadavg]

- [vm.loadavg](../../../core/libs/prx/libkernel/System/src/SystemConfiguration.cpp) (libkernel) - `sysctl` {`CTL_VM`, `VM_LOADAVG`}, `sysctlbyname` and `sysctlnametomib` return -1 with `ENOENT`, leaving the output and length untouched. A PS5 Pro payload process (firmware 13.60) gets -1 with `ENOENT` for the name, the MIB and `sysctlnametomib`; a title process was not measured. A write throws because the console's answer was not measured. ProsperoCraft (PPSA99874) reads it at start-up through its Java 25 runtime's own `getloadavg`, which returns -1 when the call fails.

## change [sceKernelGettimezone]

- [sceKernelGettimezone](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) reports the host zone until `sceRtcSetConf` stores a guest timezone, then returns the stored `{tz_minuteswest, tz_dsttime}`. The host fallback uses the standard offset in minutes east of UTC and the daylight adjustment in effect now, in minutes. This seasonal rule is inferred from payload measurements on different firmware versions. After the firmware 11.60 call in Central European winter time (2026-11-07), the initially zeroed buffer held 60 and 0. Whether the second word was written is unknown. US Eastern in summer returned -300 and 60 (firmware 13.40, 2026-10-19) and Moscow returned 180 and 0 (PS5 Pro, firmware 13.60). A null output pointer returns 0 here and on firmware 11.60. A title process and both seasons on the same console were not measured. The Windows limits of the entry above apply.
