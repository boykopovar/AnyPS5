# libSceNKWebKit

## add Silent stubs

- [WKPage content extraction and profiling controls](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKPageGetContentsAsString`, `WKPageGetContentsAsMHTMLData`, `WKPageGetSelectionAsWebArchiveData` and `WKPageRenderTreeExternalRepresentation` throw while the page has a running web process, because no document tree exists. A page gets one at its first load, or earlier through a related page, and loses it when the process ends. Without one they call back with empty content. `WKPageGetBytecodeProfile` and `WKPageGetSamplingProfilerOutput` call back with empty content on every open page. On a closed page none of them calls back, where upstream answers with an empty result.

## remove pnGWJKqlAss

## remove HFaF1BclnSo

## remove wyMkX6F1ijI

## remove tnytRb-rZp4

## remove Ck7bElZaJ-4

## remove jLmjAIno8oQ
