# libSceRtc

## change a blank zone after seconds is accepted

- [sceRtcParseDateTime](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - a blank zone after seconds returns `BAD_PARSE`, or succeeds with offset 0 when the byte after the terminator is uppercase `T`, as measured with fully allocated input storage in a payload process on PS5 firmware 13.42 and 13.60 (bytes 0 and `T`). The console takes any zone whose second character is `T` as UT, and for a blank zone that character lies after the terminator. A byte after the terminator that cannot be read counts as not `T`; that case, and a zone of another non-letter followed by `T` (`1T`, `(T`), which returns `BAD_PARSE` here, are unmeasured. Closes when: both are measured on a PS5.
