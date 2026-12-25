# libSceNKWebKit

## add Functional

- [WKFrame resource and page queries](../../../core/libs/prx/libSceNKWebKit/src/Frame.cpp) (libSceNKWebKit) - `WKFrameGetPage` returns the page of a frame until the page closes or its process ends; `WKFrameIsMainFrame` returns false after that, as upstream does. `WKFrameGetMainResourceData` and `WKFrameGetWebArchive` throw for every frame a web process made, which a page created with a related page can have before its first load: upstream takes a callback for both, and the signatures here take none. `WKFrameGetCertificateInfo` returns an object without certificates, a new one at every commit, as upstream 610.2.2 and 613.1.17 do. In a program of SDK version 9.00 or later it returns null, as in upstream 616.1.27; the 13.42 module returns 0.
