# libSceNKWebKit

## remove | `WKPageSetPageDiagnosticLoggingClient` |

## add Functional

- [Page diagnostic logging client](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - only the results of page loads are logged (`telemetryPageLoad`). With `WKPreferencesSetDiagnosticLoggingEnabled` the web process logs more, partly sampled at random; a load of a page that has a client then throws. Follows [WebPageProxy.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/WebPageProxy.cpp#L10340-L10382) and was compared with upstream 613.1.17 built for PC for loads under two seconds. Closes when: compared with a console module.
