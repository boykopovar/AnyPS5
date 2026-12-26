# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - without a document tree `WKPageGetContentsAsString` and `WKPageRenderTreeExternalRepresentation` throw while the page is open in a running web process. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` then answer with an empty string and `WKPageGetSelectionAsWebArchiveData` with empty data, on a later main loop turn; without a web process null replaces the data. An ending process answers open questions so before the terminated callback, in the order asked, upstream in hash table order. Below SDK version 6.00 these answers come at once and with an error, also when a page closes or, except for the selection, commits a load, as in 610.2.2; if the first answer at a commit ends the process, another follows the terminated callback, upstream none. `WKPageGetContentsAsMHTMLData` never calls back, as upstream.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
