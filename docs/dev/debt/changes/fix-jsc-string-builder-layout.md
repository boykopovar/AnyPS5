# libSceJsc

## change [WTF time comparison and StringBuilder::isAllASCII]

- [WTF time comparison and StringBuilder::isAllASCII](../../../core/libs/prx/libSceJsc/src/WtfUrl.cpp) - the console WTF version, the `ClockType` width (modelled as 32-bit) and the `Seconds` and `StringBuilder` layouts are unmeasured; only the test harness builds these objects. `TimeWithDynamicClockType::operator<` and `Seconds::operator+` follow [TimeWithDynamicClockType.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f97/Source/WTF/wtf/TimeWithDynamicClockType.cpp#L95-L99) and [its header](https://github.com/WebKit/WebKit/blob/c55364d53f97/Source/WTF/wtf/TimeWithDynamicClockType.h#L82-L85); `isAllASCII` takes both builders of libSceNKWebKit ([WtfStringBuilderLayout.hpp](../../../core/libs/prx/libSceJsc/include/WtfStringBuilderLayout.hpp)). Different clock types, an overflowed builder, a nonzero length without characters and null pointers throw where WebKit crashes or faults.
