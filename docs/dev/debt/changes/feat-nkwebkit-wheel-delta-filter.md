# libSceNKWebKit

## add Functional

- [WebCore::WheelEventDeltaFilter::create](../../../core/libs/prx/libSceNKWebKit/src/WheelEventDeltaFilterFactory.cpp) (libSceNKWebKit) - the legacy factory return and virtual table are unverified on console. The filter follows the non-Mac implementation in [WheelEventDeltaFilter.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/page/WheelEventDeltaFilter.cpp#L43-L127) with inline storage for the last three inputs. Runtime type information and the private deque layout are unmodeled. Closes when: compared with a console module.
