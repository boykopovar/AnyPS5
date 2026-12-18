# libSceNKWebKit

## add Functional

- [NetworkBackendDispatcherHandler.cpp](../../../core/libs/prx/libSceNKWebKit/src/NetworkBackendDispatcherHandler.cpp) (libSceNKWebKit) - implements `Inspector::NetworkBackendDispatcherHandler` constructors, deleting destructor, and `LoadResourceCallback` (`sendSuccess`, `~LoadResourceCallback`) from [InspectorBackendDispatcher.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InspectorBackendDispatcher.cpp), [Network.json](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/protocol/Network.json), and codegen templates; `sendSuccess` formats JSON via `WTF::StringBuilder` instead of `JSON::Object::writeJSON`, and `BackendDispatcher` / `CallbackBase` layouts are unmeasured on hardware. Closes when: compared with a console module.

## remove `_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i`

## remove `_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev`

## remove `_ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_`

## remove `_ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev`

## remove `_ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev`
