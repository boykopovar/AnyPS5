# libSceNKWebKit

## remove | `WKPageCallAfterNextPresentationUpdate` |

## add Functional

- [Presentation update callback](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - nothing is painted: `WKPageCallAfterNextPresentationUpdate` answers at the start of the next turn of the main run loop, before the tasks that wait there, as the drawing monitor of upstream's coordinated graphics does without GTK. A later call replaces a waiting one, and a call made inside the callback or waiting when the page closes or its process ends is dropped, as in upstream 613.1.17 built for PC, which keeps one made inside for a new web process. Without a web process the answer comes inside the call, with an error object. From SDK version 9.00 on the error is null, a call made inside the callback gets its own answer and a waiting one is answered at that end, as in 616.1.27. With a web process a call from another thread, and the end of a page there, take effect on the main run loop: the answer can come after the ending call. Closes when: compared with a console module.
