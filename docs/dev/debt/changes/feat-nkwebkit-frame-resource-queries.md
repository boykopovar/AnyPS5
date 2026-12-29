# libSceNKWebKit

## add Functional

- [WKFrame resource and page queries](../../../core/libs/prx/libSceNKWebKit/src/PageContentExtract.cpp) (libSceNKWebKit) - `WKFrameGetCertificateInfo` returns null until the first load commits, then an object without certificates, because no page comes from the network; from SDK version 9.00 on it always returns null, as 616.1.27 does; [544f551e5ba](https://github.com/boykopovar/AnyPS5/commit/544f551e5ba) read 0 from the 13.42 module. `WKFrameGetResourceData` and `WKFrameGetWebArchive` answer with empty data, because no subresource loads and because upstream makes no archive in builds not for Apple; asked after the page has closed, they answer with null once its web process ends. `WKFrameGetMainResourceData` gives one byte per character for any ASCII string that was loaded, upstream only if the string is stored so.
