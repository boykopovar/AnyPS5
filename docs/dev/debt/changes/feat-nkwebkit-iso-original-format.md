# libSceNKWebKit

## add Functional

- [ISOOriginalFormatBox](../../../core/libs/prx/libSceNKWebKit/src/IsoBoxParsing.cpp) (libSceNKWebKit) - the [WebKit parser](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/iso/ISOOriginalFormatBox.cpp) reads a big-endian format code after the ISO box header. The 48-byte layout and virtual parse slot follow the existing ISOBox and dataFormat accessor. The same limits apply to resizable views and uuid headers as in ISOBox. No console comparison. Closes when: verified against a console module.
