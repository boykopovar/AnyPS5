# libSceNKWebKit

## change [parseDateFromNullTerminatedCharacters(const char*, bool&)]

- [parseDateFromNullTerminatedCharacters(const char*, bool&)](../../../core/libs/prx/libSceNKWebKit/DateParsing.cpp) (libSceNKWebKit) - is not measured on a device. Where pinned [DateMath.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f97/Source/WTF/wtf/DateMath.cpp#L684-L988) overflows a signed integer, which is undefined there, the `YYYY/MM/DD` day count and the `GMT+hh:mm` minute total wrap around: PC builds of upstream 610.2.8, 613.1.17 and 616.1.27 give the same dates. From 9.00 on, WebKit 616 also takes the word ` at ` [between the date and the time](https://github.com/WebKit/WebKit/blob/c716fcf51af231779909f2117b69e6ff034a1bd0/Source/WTF/wtf/DateMath.cpp#L842); such a date is invalid here in every version. Comment nesting beyond `int` throws, and so does a null argument, where WebKit faults.

## add Functional

- [Frame data that two threads use](../../../core/libs/prx/libSceNKWebKit/src/Frame.cpp) (libSceNKWebKit) - `WKFrameCopyURL`, `WKFrameCopyProvisionalURL`, `WKFrameCopyUnreachableURL`, `WKFrameCopyTitle`, `WKFrameCopyMIMEType`, `WKFrameGetFrameLoadState` and `WKFrameGetCertificateInfo` read the frame without a lock, as upstream, while the main run loop changes it. On another thread they can crash. Seen in the code, not in a run. Closes when: a frame has a lock.
- [Policy answers on two threads](../../../core/libs/prx/libSceNKWebKit/src/Types.hpp) (libSceNKWebKit) - a policy listener has no lock, as upstream. When a program answers it on another thread at the moment the page asks its next question, which ignores the listener before it, the answer can run twice or crash. Seen in the code, not in a run. Closes when: a listener takes only the first answer under a lock.
