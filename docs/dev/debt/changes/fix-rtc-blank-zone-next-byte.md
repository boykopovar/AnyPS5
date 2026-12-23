# libSceRtc

## change a blank zone after seconds is accepted

- [sceRtcParseDateTime](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - two zones are unmeasured: a blank zone whose byte after the terminator cannot be read, which counts as not `T` here, and another non-letter followed by `T` (`1T`, `(T`), which returns `BAD_PARSE` here. The console takes any zone whose second character is `T` as UT, and for a blank zone that character lies after the terminator: with a readable byte there, a blank zone after seconds succeeds with offset 0 for an uppercase `T` and returns `BAD_PARSE` otherwise, as measured with fully allocated input storage in a payload process on PS5 firmware 13.42 and 13.60 (bytes 0 and `T`). Closes when: both are measured on a PS5.
