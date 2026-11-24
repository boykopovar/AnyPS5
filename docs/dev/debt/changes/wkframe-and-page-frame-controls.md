# libSceNKWebKit

## add Silent stubs

- [WKFrame and WKPage frame controls](../../../core/libs/prx/libSceNKWebKit/src/PageFrame.cpp) (libSceNKWebKit) - `WKPageLookUpFrameFromHandle` looks up frames by handle on the page's frame list (including the main frame created with the page), `WKPageGetSourceForFrame` returns `frame->source` (or empty string / null if closed or unowned) from in-memory model state, and `WKFrameGetResourceData` looks up `url->text` in `Frame::resourceData` (returning data only when present in the in-memory model); dynamic subframe creation, frame loading, network-backed resource caching, and live DOM tree serialization remain unmodeled.

## remove OS2EuVvqy6g

## remove plbxmi4Te84

## remove heyzb1EgSYg
