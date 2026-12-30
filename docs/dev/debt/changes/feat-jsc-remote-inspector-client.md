# libSceJsc

## add Functional

- [Inspector::RemoteInspector::singleton and setClient](../../../core/libs/prx/libSceJsc/src/ApiBridge.cpp) (libSceJsc) - need libSceNKWebKit loaded to supply the inspector used by the remote targets. With only libSceJsc loaded both throw. The client is borrowed. Calls on its table and the [capability refresh](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote/RemoteInspector.cpp#L145-L176) follow the public WebKit source. A connected client that needs a new listing still throws. The [socket singleton](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote/socket/RemoteInspectorSocket.cpp#L42-L56) and the callback layout have not been measured on a console. Closes when: a console trace confirms the calls and a connected client can receive a listing.
