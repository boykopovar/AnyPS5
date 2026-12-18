# libSceNKWebKit

## add Unknown function info

- [FloatRect::fitToPoints (3 points)](../../../core/libs/prx/libSceNKWebKit/src/FloatRectFitThree.cpp) (libSceNKWebKit) - console ABI and behavior are unmeasured. The adapter uses the existing 8-byte point and 16-byte rectangle layouts and the [3-point reduction](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/FloatRect.cpp) from WebKit `c55364d53f971f63a709976f168d932d558b8909`, preserving its ordered `std::min`/`std::max` results for NaNs and signed zero. Unreadable inputs and unwritable output throw as a host-safety fallback; all points are copied before writing an aliased rectangle. No title was run.
