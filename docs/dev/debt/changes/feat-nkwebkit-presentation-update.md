# libSceNKWebKit

## remove | `WKPageCallAfterNextPresentationUpdate` |

## add Functional

- [Presentation update callback](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - nothing is painted: `WKPageCallAfterNextPresentationUpdate` answers at the start of the next turn of the main run loop, before the tasks that wait there, as the drawing monitor of upstream's coordinated graphics does without GTK. A later call replaces a waiting one, and a call made inside the callback is dropped, both as in upstream 613.1.17 built for PC. Closes when: compared with a console module.
