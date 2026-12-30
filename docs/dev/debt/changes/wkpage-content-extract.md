# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageRenderTreeExternalRepresentation` throws while the page is open in a running web process, because nothing is laid out. `WKPageGetContentsAsString` throws there for an HTML document and when a user style sheet exists, because the text depends on the layout; a `text/plain` document and a page without a document are answered. `WKPageGetSourceForFrame`, asked through another page of the process, answers with an empty string for a frame whose page was closed in the same turn; upstream still reads the source then. `WKPageGetSelectionAsWebArchiveData` answers with empty data, or with null when no web process answers, below SDK version 6.00 with an error. `WKPageGetContentsAsMHTMLData` never calls back, as upstream built for PlayStation.
- [WKPage profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` answer with an empty string, because no script runs. The answer comes on a later turn of the main run loop; below SDK version 6.00, without a running web process, it comes inside the call.

## add Functional

- [Open questions about page contents](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - an ending process answers the open questions of its pages before the terminated callback, in the order asked, upstream in hash table order. A process that ends before it has an identifier keeps them until the last page lets go of it, at a new load or at its release, as upstream. Once the web process has handled the close of a page, further questions of that page wait for the end of the process if another page keeps it; one asked right after `WKPageClose` is still answered. Below SDK version 6.00 the answers come at once and with an error, page by page in the order the pages were added, also when a page closes or, for questions that return a string, commits a load, as in 610.2.2. Not compared with a console module. Closes when: compared with a console module.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
