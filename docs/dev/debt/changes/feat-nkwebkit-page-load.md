# libSceNKWebKit

## remove | `WKErrorCopyDomain` |

## remove | `WKErrorCopyFailingURL` |

## remove | `WKErrorGetErrorCode` |

## remove | `WKPageGetContext` |

## remove | `WKPageLoadData` |

## remove | `WKPageLoadDataWithUserData` |

## remove | `WKPageLoadHTMLString` |

## remove | `WKPageLoadHTMLStringWithUserData` |

## remove | `WKPageLoadPlainTextString` |

## remove | `WKPageLoadPlainTextStringWithUserData` |

## remove | `WKPageSetPageLoaderClient` |

## remove | `WKPageSetPageNavigationClient` |

## remove | `WKPageSetPageStateClient` |

## remove | `WKPageStopLoading` |

## remove | `WKViewCreate` |

## remove | `WKWebsiteDataStoreGetDefaultDataStore` |

## change [WKRunLoop main run loop dispatch]

- [WKRunLoop main run loop dispatch](../../../core/libs/prx/libSceNKWebKit/src/RunLoop.cpp) (libSceNKWebKit) - timers, `RunLoop::cycle` and the run loops of other threads are missing. The main thread is the first one that calls `WKRunLoopInitializeMain` or creates an API object. On any other thread `WKRunLoopRunMain` throws, where upstream enters that thread's own empty loop. A second `WKRunLoopInitializeMain` keeps the waiting tasks, as upstream does. Rounds, nested runs and stops follow the pinned WTF `RunLoop.cpp` and `RunLoopGeneric.cpp`: a stop ends the innermost running loop after its current round, and has no effect when no loop runs. One difference: a nested run starts at once with the tasks the outer round still holds, where `RunLoopGeneric.cpp` first waits for a wake-up. Upstream waits until something else wakes it, and here only a call from another thread would. Not compared with a console module. Closes when: compared with a console module.

## change [Page navigation queries]

- [Page navigation queries](../../../core/libs/prx/libSceNKWebKit/src/PageNavigation.cpp) (libSceNKWebKit) - `WKPageCanGoBack` and `WKPageCanGoForward` return false for every page. The loads implemented so far hand their data in and never enter the session history upstream (`SessionHistoryVisibility::Hidden`); loads that do still throw.

## change [Page edge pinning queries]

- [Page edge pinning queries](../../../core/libs/prx/libSceNKWebKit/src/PagePinning.cpp) (libSceNKWebKit) - `WKPageIsPinnedToLeftSide`, `WKPageIsPinnedToRightSide`, `WKPageIsPinnedToTopSide` and `WKPageIsPinnedToBottomSide` return true, the upstream start value, until a document is committed, and throw after that: the answer then depends on layout, which is not implemented.

## change [WTF callOnMainThread and callOnMainRunLoop]

- [WTF callOnMainThread and callOnMainRunLoop](../../../core/libs/prx/libSceNKWebKit/src/WtfMainThread.cpp) (libSceNKWebKit) - console execution is unverified. The 8-byte `Function` and `[D1, D0, call]` vtable follow the pinned [Function.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Function.h#L37-L121). A null or empty `Function` throws. A cross-thread `AndWait` rethrows the callable's exception after destroying it. An `AndWait` from another thread blocks forever if the WKRunLoop never runs again. Otherwise follows [MainThread.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MainThread.cpp#L66-L145) without `USE(WEB_THREAD)`. Closes when: compared with a console module.

## change nothing outside tests creates an `OpenPanelParameters` (`WKPageSetPageUIClient`

- [WKOpenPanelParametersCopyAllowedMIMETypes](../../../core/libs/prx/libSceNKWebKit/src/OpenPanelParameters.cpp) (libSceNKWebKit) - nothing outside tests creates an `OpenPanelParameters`: `WKPageSetPageUIClient` is unimplemented and nothing can click an `<input type="file">`, so titles never receive an instance yet. Extension mapping is bounded by [Mime.cpp](../../../core/libs/prx/libSceNKWebKit/src/Mime.cpp)'s table, and console ABI and behavior are unverified. Otherwise derives allowed MIME types via `WebCore::MIMETypeRegistry::allowedMIMETypes` following `APIOpenPanelParameters.cpp` and `MIMETypeRegistry.cpp`, lowercasing ASCII MIME types, mapping known extensions (leading dot trimmed), deduplicating in order, and skipping unknown extensions.

## change [Process pool process termination and visited links]

- [Process pool process termination and visited links](../../../core/libs/prx/libSceNKWebKit/src/ContextTermination.cpp) (libSceNKWebKit) - `WKContextDisableProcessTermination` and `WKContextEnableProcessTermination` only store a flag that nothing reads: the process of a page ends one main loop turn after its last page closes, at once in a program of SDK version below 6.00, where upstream keeps it while termination is disabled. `WKContextAddVisitedLink` and `WKContextClearVisitedLinks` keep the visited links on the process pool in host memory; no page asks for them.

## add Functional

- [View and page creation](../../../core/libs/prx/libSceNKWebKit/src/PageLoad.cpp) (libSceNKWebKit) - nothing is laid out or painted: `WKViewPaint` and the view client throw, and `WKPageGetRenderTreeSize` throws while the page has a web page, and for good once a web process ended with a document, because upstream keeps the last size. A context with an injected bundle throws at the first load. The default page group has an empty identifier, where upstream makes up a unique one. A configuration without a context raises a guest fault, and so does removing the preferences of a page group (`WKPageGroupSetPreferences` with NULL): at once when the group has a page, otherwise at the next page that takes its preferences from the group. Upstream uses a null pointer in these cases. `WKViewCreate` otherwise follows `PlayStationWebView` and `WebProcessPool::createWebPage` of the pinned WebKit. Not compared with a console module. Closes when: compared with a console module.
- [Page loads](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - no network, script or style engine runs, only a fixed sequence of steps. A fragment of the shown address, a process swap on navigation, user scripts, a custom text encoding, the encoding detector and a `javascript:` base address throw; null data raises a guest fault. `WKPageCopyTitle` is still empty inside `didFinishNavigation`, because the title arrives in a later task (below 6.00 it is there already); upstream has it there after 500 ms of parsing. Compared with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Differences: the title of a page that starts another load inside its start callback may come later or not at all, from 6.00 on a question asked in that callback is answered before the title changes, not after, and pages of one process learn of its end in creation order, upstream in hash table order. Closes when: compared with a console module.
- [Upstream version of a page load](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - the SDK version of the program chooses the upstream version that page loads follow, our rule: a console takes the module from its system. From 9.00 on it is 616.1.27: a commit brings no certificate, and `WKPageStopLoading` or another load right after `WKFramePolicyListenerUse` overtakes that answer, so the first load never starts and reports no error. Other programs get 613.1.17, where it starts and fails with error 302. Below 6.00 the end of a process, the choice which addresses need another process, the questions about page contents, the moment of the title, changes made inside `didFinishNavigation` and the decoding of text follow 610.2.2, the rest 613.1.17; there 610 also replaces a `blob:` base address by a new one, here not. Closes when: a console shows which version old programs meet.
- [Programs below SDK version 3.00](../../../core/libs/prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp) (libSceNKWebKit) - they are served as 610.2.2, though Sony published 608.1.48 for them. Compared in the text of 68 files, not in a build: a load takes the same steps, but in 608 the answer "ignore" for a load that another one overtook also drops the address of the newer load, a navigation client of version 4 exists, most object numbers differ, and about 100 preferences are missing, new or declared with another default. Closes when: programs below 3.00 follow 608.1.48.
- [Loads lost with a web process](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - a load stays pending without an outcome when its page terminates the new web process inside `didSwapWebProcesses`, or from SDK version 6.00 on inside an answer that the web process before still owed; after the second, later loads of the page start no process. Below 6.00 a load is dropped when the terminated callback of one page starts it in another page of the same process that has not been told yet. PC builds of upstream do the same, 610.2.8, 613.1.17 and 616.1.27 in the first case, the last two in the second and 610.2.8 in the third. A page that closes inside such an answer does not join the new process and gets no `didSwapWebProcesses`; 613.1.17 ends there, 616.1.27 only when no other page is open. Not compared with a console module. Closes when: compared with a console module.
- [Processes of related pages](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - a page stays without a working process when its related page terminates itself inside `didSwapWebProcesses` while a load of the page waits for that process: later loads start no process and `WKPageTerminate` does nothing, as in upstream 610.2.8, 613.1.17 and 616.1.27. Below 6.00 the same happens when the related page closes itself there, and upstream 610.2.8 ends with an error. A page that is closed at that moment does not join the process and gets no `didSwapWebProcesses`, where 610.2.8 crashes and 11.x would keep the closed page in the process. From 6.00 on `WKPageTerminate` inside an answer that the end of a process gives tells that end once, 613.1.17 and 616.1.27 twice. Not compared with a console module. Closes when: compared with a console module.
- [Callbacks that throw](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - when a callback of the program throws, the callbacks behind it in the same step are lost, for example `webProcessDidTerminate` of the other pages of the process. Only our own clean-up still runs before the error goes on: the closing of a page and the end of a web process. Upstream has none for this case, since 610.2.8, 613.1.17 and 616.1.27 are all compiled with [`-fno-exceptions`](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/cmake/WebKitCompilerFlags.cmake#L104). Closes when: a console shows what a program meets after such an exception.
- [Process swaps on navigation](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - outside a context with a single web process, a load that upstream moves to another web process throws: a load to another site while process swaps are on, `WKFramePolicyListenerUseInNewProcess`, and an answer with another website data store. The context's own setting switches process swaps on or off; without one the preferences of its last created view do. What counts as another site follows the upstream version of the page load. From 9.00 on upstream also takes a change of that preference made while a page uses it, and keeps it for the context; here only the next view reads it. Compared in 100 scenes with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27, where the first one ends as soon as a second process would start. Not compared with a console module. Closes when: a page can continue in another web process.
- [Page navigation, loader and state clients](../../../core/libs/prx/libSceNKWebKit/src/PageLoad.cpp) (libSceNKWebKit) - `renderingProgressDidChange`, `didLayout` and `didFirstVisuallyNonEmptyLayoutForFrame` throw when they fall due. `WKPageSetPageLoaderClient` with NULL leaves an empty loader client behind, so of the load and termination callbacks the navigation client then gets only `didFinishDocumentLoad`, as upstream does. Callbacks for authentication, redirects, downloads, gestures and the back-forward list are accepted and never called, because no load that can run reaches them. A client newer than version 3 (navigation), 6 (loader) or 0 (state) replaces the one before and calls nothing, as upstream does. A negative client version and a loader client with a callback that 11.x removed raise a guest fault, where upstream asserts or reads out of bounds. Not compared with a console module. Closes when: compared with a console module.
- [Documents that can be loaded](../../../core/libs/prx/libSceNKWebKit/src/DocumentNeeds.cpp) (libSceNKWebKit) - the document is parsed into a tree ([DocumentReader.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentReader.cpp)), nothing in it runs, loads or is laid out. A load throws by name for an element or attribute that runs a script, loads something else (image, frame, media, text track, plug-in, style sheet, preload, `manifest`, `background`, an address in an SVG or its animations) or needs a form, and for `http-equiv=refresh`. With JavaScript off, scripts and event attributes do not count; the preferences are asked again at the commit. From 9.00 on `<template shadowrootmode>` throws. Style text, also in SVG attributes, is searched, not parsed: a backslash, `@import`, `image-set(` or a `url(` that is not a fragment (any, with `@font-face` or below 6.00) stops the load, even in a comment or a user style sheet. Closes when: scripts, style sheets and subresources are handled.
- [Text encodings of documents](../../../core/libs/prx/libSceNKWebKit/src/DocumentDecoder.cpp) (libSceNKWebKit) - UTF-8, UTF-16 and windows-1252 are decoded. Every other encoding, passed, declared or set as the default, throws, also a name WebKit does not register, where upstream falls back to the default. The encoding detector throws. Below 6.00, a UTF-8 text that ends inside a character of its title tells that title once; upstream tells it before and after the network callbacks. Closes when: the other encodings of the WHATWG list are decoded.
