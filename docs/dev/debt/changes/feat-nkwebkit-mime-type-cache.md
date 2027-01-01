# libSceNKWebKit

## add Functional

- [MIMETypeCache](../../../core/libs/prx/libSceNKWebKit/src/MimeTypeCache.cpp) (libSceNKWebKit) - not compared with a console module. Follows 613.1.17 [MIMETypeCache.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/MIMETypeCache.cpp) with its nine virtual slots, 40 bytes and hash tables, which step after a collision as the title's WebKit does. Titles below 6.00 have another slot order and optional layout and stop by name; the 3.20 names `initializeCache` and `staticContainerTypeList` stay stubs. The 6.00 forms of `initializeCache` and `isStaticContainerType` have no export here, so a deriving class must bring both. A null type in `addSupportedTypes` stops, as upstream crashes. A call checks its objects and arguments once; what they point to is read directly (8 bytes: 600 ns checked, 0.5 ns direct on a Ryzen 5 5600X). Closes when: the older form and the stubs are written and all is compared with a console module.

## remove `_ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE`

## remove `_ZN7WebCore13MIMETypeCache14supportedTypesEv`

## remove `_ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE`

## remove `_ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE`

## remove `_ZN7WebCore13MIMETypeCacheC1ERKS0_`

## remove `_ZN7WebCore13MIMETypeCacheC1Ev`

## remove `_ZN7WebCore13MIMETypeCacheC2ERKS0_`

## remove `_ZN7WebCore13MIMETypeCacheC2Ev`

## remove `_ZN7WebCore13MIMETypeCacheD0Ev`

## remove `_ZN7WebCore13MIMETypeCacheD2Ev`

## remove `_ZN7WebCore13MIMETypeCacheaSERKS0_`

## remove `_ZNK7WebCore13MIMETypeCache7isEmptyEv`
