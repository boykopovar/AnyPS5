# libSceRtc

## add Functional

- [sceRtcConvertLocalTimeToUtc](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - the lower bound in the earlier range entry no longer applies in this direction. A negative UTC result wraps modulo 2^64. On [PS5 firmware 11.60, case b.3](https://github.com/boykopovar/AnyPS5/pull/32978#issuecomment-8092952259), a payload at UTC+1 converted local tick 23130 to 18446744070109574746 with return code 0. Other offsets and daylight transitions near tick 0 are unmeasured. A source, first estimate or result past year 9999 still returns `0x80B50003` without writing, although case b.4 converted a local tick one hour past that limit back to the last tick of year 9999. The console’s upper cutoff remains unknown.
