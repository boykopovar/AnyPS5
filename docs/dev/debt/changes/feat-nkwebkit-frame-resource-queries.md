# libSceNKWebKit

## add Functional

- [WKFrame resource and page queries](../../../core/libs/prx/libSceNKWebKit/src/Frame.cpp) (libSceNKWebKit) - `WKFrameGetPage` returns the page of a frame until the page closes or its process ends; `WKFrameIsMainFrame` returns false after that, as upstream does. `WKFrameGetMainResourceData` and `WKFrameGetWebArchive` throw for every frame a web process made, which a page created with a related page can have before its first load: upstream takes a callback for both, and the signatures here take none. `WKFrameStopLoading` and `WKFrameGetCertificateInfo` have no effect and return null, as upstream does.
