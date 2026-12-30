# libSceNKWebKit

## change [Inspector::ScriptCallFrame]

- [Inspector::ScriptCallFrame](../../../core/libs/prx/libSceNKWebKit/src/InspectorScriptCallFrame.cpp), [ScriptCallStack](../../../core/libs/prx/libSceNKWebKit/src/InspectorScriptCallStack.cpp) and [AsyncStackTrace](../../../core/libs/prx/libSceNKWebKit/src/InspectorAsyncStackTrace.cpp) (libSceNKWebKit) - the frame has 40 bytes for programs from SDK 9.00 on, as in the 11.x source, and 32 below, as in [WebKit 613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptCallFrame.h#L60-L64), with a 64-bit `sourceID` below SDK 6.00; the stack has 40 or 24. Only offsets 16, 20 and 24 of the 613 form were read from a console module (#16509). An `at` past the end, a wrapping count, a removal from a parent without children, frames without a buffer and null objects throw. The JSON is that of a WebKit 610.2.8 build. Closes when: compared with a console module.
