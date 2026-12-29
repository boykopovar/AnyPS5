# libSceNKWebKit

## add Functional

- [WKFrameCanShowMIMEType](../../../core/libs/prx/libSceNKWebKit/src/Frame.cpp) (libSceNKWebKit) - not compared with a console module. `WKFrameCanShowMIMEType` returns false in a program of SDK version 9.00 or later, as upstream 616.1.27 does without reading its arguments. In every other program it asks `WebCore::MIMETypeRegistry::canShowMIMEType`, returns false for a frame without a page, and throws `std::invalid_argument` on null or invalid references.
