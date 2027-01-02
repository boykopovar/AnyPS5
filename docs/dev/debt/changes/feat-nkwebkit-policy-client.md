# libSceNKWebKit

## remove | `WKPageSetPagePolicyClient` |

## add Functional

- [Page policy client](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - the callbacks for new windows and a policy that cannot be carried out are accepted and never called: no load opens a window, and an answer that cannot be shown throws. The navigation question carries the type "other", "form resubmitted" for a repeated POST or the reload of a page requested with one, "reload" for other reloads, or "back or forward" for a list item that is not the first page of a process, and no modifiers, mouse button or user data: every load comes from the title. Follows [WKPage.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/API/C/WKPage.cpp#L1313-L1385) and was compared case by case with upstream 613.1.17 built for PC. A client with `unableToImplementPolicy` raises a guest fault in a program of SDK version 9.00 or later, where upstream 616.1.27 ends the program. Closes when: compared with a console module.
