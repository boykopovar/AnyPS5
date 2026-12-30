# libSceNKWebKit

## add Functional

- [Inspector::ConsoleMessage::incrementCount and updateRepeatCountInConsole](../../../core/libs/prx/libSceNKWebKit/src/InspectorConsoleMessage.cpp) (libSceNKWebKit) - both use the count at byte 80 below SDK 3.00 because [608](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/JavaScriptCore/runtime/ConsoleTypes.h#L49) uses a four-byte MessageType. Otherwise the count starts at byte 72. The [event](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/ConsoleMessage.cpp#L334-L338) includes fresh wall time from SDK 9.00 on. SDK zero follows 613 and sends only the count. Null pointers and failed count reads or writes throw std::invalid_argument. Closes when the offsets, single-router dispatcher layout and event data are verified on console.

## remove | `_ZN9Inspector14ConsoleMessage26updateRepeatCountInConsoleERNS_25ConsoleFrontendDispatcherE` | `3BVpZh2e4Ho` |
