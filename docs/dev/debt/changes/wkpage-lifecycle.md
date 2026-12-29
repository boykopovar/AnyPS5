# libSceNKWebKit

## add Functional

- [WKPage close and DOM animation suspension controls](../../../core/libs/prx/libSceNKWebKit/src/PageLifecycle.cpp) (libSceNKWebKit) - `WKPageSuspendActiveDOMObjectsAndAnimations` and `WKPageResumeActiveDOMObjectsAndAnimations` only record the state; the documents that can be loaded hold nothing to suspend. `WKPageClose` drops the page's queued steps and clients and detaches its frame, inspector and back-forward list without a callback to those clients, following `WebPageProxy::close`; below SDK version 6.00 open questions about page contents get their error answer inside it, as in 610.2.2; an open policy question is ignored and leaves the load state as it is. Not compared with a console module. Closes when: compared with a console module.

## remove h2cIHUQsu9w

## remove 3GC9QQlTKoU

## remove WtwJKh+NPQU
