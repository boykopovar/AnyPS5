# libSceNKWebKit

## add Silent stubs

- [WKPageGetAllowsRemoteInspection, WKPageSetAllowsRemoteInspection](../../../core/libs/prx/libSceNKWebKit/src/PageState.cpp) (libSceNKWebKit) - store and return a remote inspection flag; nothing reads it and no inspector server is started. It starts true; for programs of system version 9.00 and later with the last value of `JSRemoteInspectorSetInspectionEnabledByDefault`, true if that was never called. After `WKPageClose` both fault, because WebKit 610 and 613 read a null pointer there; from 9.00 on the getter returns false and the setter does nothing, as in 616.1.
- [WKPageCopyPendingAPIRequestURL, WKPageCopyPageConfiguration](../../../core/libs/prx/libSceNKWebKit/src/PageState.cpp) (libSceNKWebKit) - copy the pending request URL that a `WKPageLoad*` call sets and the configuration that `WKViewCreate` completes; not compared with a console module. Closes when: compared with a console module.
