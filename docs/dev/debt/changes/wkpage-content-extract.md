# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - without a document tree `WKPageGetContentsAsString` and `WKPageRenderTreeExternalRepresentation` throw while the page is open in a running web process. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` then answer with an empty string and `WKPageGetSelectionAsWebArchiveData` with empty data, on a later main loop turn; without a web process null replaces the data. `WKPageGetContentsAsMHTMLData` never calls back, as upstream.

## add Functional

- [Open questions about page contents](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - an ending process answers the open questions of its pages before the terminated callback, in the order asked, upstream in hash table order. A process that ends before it has an identifier keeps them until the last page lets go of it, at a new load or at its release, as upstream. Below SDK version 6.00 the answers come at once and with an error, page by page in the order the pages were added, also when a page closes or, except for the selection, commits a load, as in 610.2.2; if the first answer at a commit ends the process, another follows the terminated callback, upstream none. Not compared with a console module. Closes when: compared with a console module.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
