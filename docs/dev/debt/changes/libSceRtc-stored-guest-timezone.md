# libSceRtc

## change [sceRtcSetConf]

- [sceRtcSetConf](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - measured in a payload process on PS5 firmware 13.60 and 11.60 ([probe and logs](https://gist.github.com/HabibUrRehmanBhattii/3d3aec924a87f65d9fed4e3b355ffd80)): arguments 1 and 2 are ignored; argument 3 is stored as `tz_minuteswest`; argument 4 `>= 0` is stored as `tz_dsttime`, `-1` stores `{tz_minuteswest, 0}`, and `<= -2` returns `0x80020016` and leaves the stored timezone unchanged. The pair is held in libkernel and `sceKernelGettimezone` reports it once stored; until then it reports the host zone (see the libkernel entry). Once stored, the six local-time conversions shift by `(tz_minuteswest + tz_dsttime)` minutes, adding the daylight amount whether or not it is in effect; that a console does this, and the daylight amount outside summer time, were not measured. Remaining unknown: why `-1` normalizes to 0, whether any state beyond the kernel timezone changes, and inputs outside the measured matrix.

## change [sceRtcFormatRFC2822LocalTime, sceRtcFormatRFC3339LocalTime]

- [sceRtcFormatRFC2822LocalTime, sceRtcFormatRFC3339LocalTime](../../../core/libs/prx/libSceRtc/Export.cpp): the native wrappers obtain the zone from a kernel timezone query, while the host uses the pair stored by `sceRtcSetConf` once one is stored and the offset at the supplied instant from the host zone until then. The kernel timezone configuration and its failure paths are not modeled. Native formatting confirms that null tick pointers select current time, RFC3339 uses two fractional digits, and explicit offsets are limited to -1439 through 1439 minutes. A stored pair whose minute sum does not fit an `int` makes the local-time formatters return `INVALID_VALUE`, as `sceRtcConvertUtcToLocalTime` does there; the console's result for such a pair was not measured.

## change [Local time beyond the host's range]

- [Local time beyond the host's range](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - when the host cannot convert an instant to local time (on Windows, before 1970 or after 3000), the zone offset is taken from the same instant moved by whole 400-year Gregorian cycles into the host's range, which keeps a POSIX `TZ` rule's offset; a zone with historical transitions gets its current rule there, not the console's offset, which is not measured outside the probe's -03:00 zone. This conversion runs only while no pair is stored: once `sceRtcSetConf` has stored one, the pair supplies the offset.
