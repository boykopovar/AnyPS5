# libSceNKWebKit

## remove | `WKContextSetConnectionClient` |

## remove | `WKContextSetHistoryClient` |

## remove | `WKContextSetInjectedBundleClient` |

## change [Navigation helpers]

- [Navigation helpers](../../../core/libs/prx/libSceNKWebKit/src/NavigationHelpers.cpp) (libSceNKWebKit) - `WKNavigationActionShouldPerformDownload` and `WKNavigationResponseCanShowMIMEType` answer the default object values (`false` and `true`): the policy question of a page load never stands for a download, and no load that can run asks about a response.

## change [Connection message posting and client configuration]

- [Connection message posting and client configuration](../../../core/libs/prx/libSceNKWebKit/src/Connection.cpp) (libSceNKWebKit) - no message is delivered, because no injected bundle runs: `WKConnectionPostMessage` only keeps the last one on the connection, and `didReceiveMessage` of the connection client is never called.

## change [WKPage visited links controls]

- [WKPage visited links controls](../../../core/libs/prx/libSceNKWebKit/src/PageVisitedLinks.cpp) (libSceNKWebKit) - no link is added to a visited link store by a load. The state that `WKPageGetAddsVisitedLinks`, `WKPageSetAddsVisitedLinks` and `WKContextSetHistoryClient` read or set therefore changes nothing on a page.

## add Functional

- [Context clients](../../../core/libs/prx/libSceNKWebKit/src/ContextClients.cpp) (libSceNKWebKit) - nothing passes between a title and a bundle, so the message callbacks of the bundle client are accepted and never called, and the user data it returns is released unread. The redirect callbacks of the history client are never called either, because no load that can run is redirected. Links a title adds when `populateVisitedLinks` asks for them change nothing on a page. Follows [WebProcessPool.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/WebProcessPool.cpp) and was compared case by case with upstream 613.1.17 built for PC. Closes when: compared with a console module.
