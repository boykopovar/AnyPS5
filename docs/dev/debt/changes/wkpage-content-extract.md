# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageGetContentsAsString` and `WKPageRenderTreeExternalRepresentation` throw while the page is open in a running web process, because no document tree exists; upstream answers with the text. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` then answer with an empty string and `WKPageGetSelectionAsWebArchiveData` with empty data, on a later main loop turn. Without a web process the answers are empty strings and null. An ending process answers every open question that way before the terminated callback, in the order they were asked, upstream in hash table order. In a program of SDK version below 6.00 such answers come at once and with an error, and a page that closes or, except for the selection, commits a load ends its questions, as in upstream 610.2.2. `WKPageGetContentsAsMHTMLData` never calls back, as upstream for PlayStation.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
