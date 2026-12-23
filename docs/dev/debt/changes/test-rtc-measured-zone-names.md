# libSceRtc

## add Unknown function info

- [sceRtcGetCurrentClock](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - a `time_zone_minutes` that moves the current tick before year 1 or past 9999 returns `0x80B50003` without writing. No source for this check is recorded: `sceRtcTickAddMinutes` wraps instead, and whether the console limits the zone, as its formatters do at 1439 minutes, is unmeasured. Closes when: 1439, 1440, `INT32_MAX` and `INT32_MIN` are measured on a PS5.
- [sceRtcConvertLocalTimeToUtc](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - for a local time that occurs twice or not at all around a daylight saving change, the offset used depends on the side of UTC: standard time in a zone east of it (Berlin, 2024-10-27 02:30 and 2024-03-31 02:30 use +60), daylight time in one west of it (New York, 2024-11-03 01:30 and 2024-03-10 02:30 use -240). The console's choice is unmeasured. Closes when: such times are converted on a PS5 set to a zone with daylight saving.
