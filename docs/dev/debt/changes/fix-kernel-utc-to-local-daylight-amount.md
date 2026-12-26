# libkernel

## change [sceKernelConvertUtcToLocaltime and sceKernelConvertLocaltimeToUtc, measured]

- [sceKernelConvertUtcToLocaltime and sceKernelConvertLocaltimeToUtc, measured](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) - a payload process on a PS5 (firmware 13.60) set to UTC-3 with Brazil's history differs from AnyPS5 in the last argument. The block's first 8 bytes hold the zone's last transition at or before the instant (`1550368800`, the end of summer time in February 2019, for every 2026 and 2038 date; `-57967200` for 1970), and AnyPS5 writes the same in a host zone with that history. The last argument is 3600 in every case but `sceKernelConvertLocaltimeToUtc` at 1970-01-01 (0), even in 2026, when the zone has had no summer time since 2019; AnyPS5 writes the same from `sceKernelConvertUtcToLocaltime` on a host with the zone's history (Linux, macOS), but 0 on Windows for 2026, and 0 from `sceKernelConvertLocaltimeToUtc` for 2026 on every host. The offsets, `dst_sec` and the converted times match the zone's history, and both calls return 0 with null outputs.

## add Functional

- [zone block of sceKernelConvertUtcToLocaltime and sceKernelConvertLocaltimeToUtc](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) - the first 8 bytes hold the last transition of the host's zone at or before the instant. On Windows the transition comes from the `icu.dll` of the system (Windows 10 1903 or later); without it, or with a `TZ` variable, it follows the C runtime's rules, which are the same for every year. A zone without a transition since 1900 gets the instant (the local time in `sceKernelConvertLocaltimeToUtc`); what a PS5 writes there is not measured.
