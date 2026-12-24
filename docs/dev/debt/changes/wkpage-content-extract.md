# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageGetContentsAsString`, `WKPageGetContentsAsMHTMLData`, `WKPageGetSelectionAsWebArchiveData` and `WKPageRenderTreeExternalRepresentation` throw once a load has given the page a web page, because no document tree exists, and call back with empty content before that. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` call back with empty content on every open page. On a closed page none of them calls back, where upstream answers with an empty result.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
