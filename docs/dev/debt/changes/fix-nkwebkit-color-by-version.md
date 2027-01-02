# libSceNKWebKit

## change [WebCore::serializationForHTML(Color)]

- [WebCore::serializationForHTML(Color)](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColorSerialization.cpp) (libSceNKWebKit) - not compared with a console module. For titles below 3.00, inline colors are read as the RGBA of WebKit 610.2; WebKit 608.1 stores ARGB, so `#000800` is written as `rgba(255, 0, 8, 0)`. For titles of 6.00 and later, out-of-line colors and color-function serialization throw through `NotImplemented_nid_no_patch`.
