# libSceJsc

## add Functional

- [PageFrontendDispatcher::frameClearedScheduledNavigation](../../../core/libs/prx/libSceJsc/src/ApiBridge.cpp) (libSceJsc) - the event requires libSceNKWebKit to supply the frontend router and JSON implementation. JSC alone throws. The [Page protocol](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/protocol/Page.json#L373-L378) and [frontend generator](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_frontend_dispatcher_implementation.py#L135-L146) define the frameId payload. The router and connected channels must remain live throughout delivery. No title or console comparison. Closes when: compared with a console module.
