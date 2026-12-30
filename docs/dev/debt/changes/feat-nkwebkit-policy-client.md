# libSceNKWebKit

## remove | `WKPageSetPagePolicyClient` |

## add Functional

- [Page policy client](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - the callbacks for new windows, responses and a policy that cannot be carried out are accepted and never called: no load that can run opens a window, and upstream asks nothing about the response of data the title hands in. The navigation question carries the navigation type "other", or "back or forward" for an item of the back-forward list that is not the first page of a process, and no modifiers, no mouse button and no user data, because every load comes from the title. Follows [WKPage.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/API/C/WKPage.cpp#L1313-L1385) and was compared case by case with upstream 613.1.17 built for PC. A client with `unableToImplementPolicy` raises a guest fault in a program of SDK version 9.00 or later, where upstream 616.1.27 ends the program. Closes when: compared with a console module.
