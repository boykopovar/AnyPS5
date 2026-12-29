# libSceNKWebKit

## remove | `WKPageCallAfterNextPresentationUpdate` |

## add Functional

- [Presentation update callback](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - nothing is painted: `WKPageCallAfterNextPresentationUpdate` answers at the start of the next turn of the main run loop, before the tasks that wait there, as the drawing monitor of upstream's coordinated graphics does without GTK. A later call replaces a waiting one, and a call made inside the callback or waiting when the page closes or its process ends is dropped, as in upstream 613.1.17 built for PC. Without a web process the answer comes inside the call, with an error object. In a program of SDK version 9.00 or later the error is null, a call made inside the callback gets its own answer and a waiting one is answered at that end, as in 616.1.27. A call from another thread takes effect on the main run loop, and so does the end of a page there: the answer at that end can come after the ending call has returned. Closes when: compared with a console module.
