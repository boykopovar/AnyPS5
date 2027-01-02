# libSceRtc

## add Functional

- [sceRtcConvertUtcToLocalTime, sceRtcConvertLocalTimeToUtc](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - known difference at the ends of the range: a source tick after year 9999, or one whose converted tick is after year 9999 or below 0, returns `0x80B50003` here and writes nothing. A PS5 (firmware 11.60, payload process at UTC+1, one or two runs) accepts some of them. `sceRtcConvertUtcToLocalTime` returned 0 for the last tick of year 9999 and wrote that tick plus one hour, returned 0 for ticks 1 microsecond and 1 second later (written values not recorded), and returned `0x80B50003` for 2^64-1. `sceRtcConvertLocalTimeToUtc` converted the tick one hour past year 9999 back, and for local tick 23130 returned 0 and wrote the difference wrapped below 0. Where the console stops accepting ticks was not measured
