# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageGetContentsAsString` and `WKPageRenderTreeExternalRepresentation` throw while the page is open in a running web process, because no document tree exists; upstream 613.1.17 answers with the text. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` then answer with an empty string and `WKPageGetSelectionAsWebArchiveData` with empty data, on a later turn of the main run loop. Without a web process the answers are empty strings and null. As upstream, a process that ends answers every open question that way before the terminated callback, and questions of a closed page whose process another page keeps wait for that. Several open questions are then answered in the order they were asked; upstream takes the order of a hash table. `WKPageGetContentsAsMHTMLData` never calls back, as upstream built for PlayStation.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
