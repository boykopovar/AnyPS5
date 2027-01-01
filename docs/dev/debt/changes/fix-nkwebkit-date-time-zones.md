# libSceNKWebKit

## change [parseDateFromNullTerminatedCharacters(const char*, bool&)]

- [parseDateFromNullTerminatedCharacters(const char*, bool&)](../../../core/libs/prx/libSceNKWebKit/DateParsing.cpp) (libSceNKWebKit) - is not measured on a device. Where pinned [DateMath.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f97/Source/WTF/wtf/DateMath.cpp#L684-L988) overflows a signed integer, which is undefined there, the `YYYY/MM/DD` day count and the `GMT+hh:mm` minute total wrap around: PC builds of upstream 610.2.8, 613.1.17 and 616.1.27 give the same dates. Comment nesting beyond `int` throws, and so does a null argument, where WebKit faults.
