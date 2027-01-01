# libSceNKWebKit

## add Functional

- [WebCore non-image MIME types](../../../core/libs/prx/libSceNKWebKit/src/MimeTypeSets.cpp) (libSceNKWebKit) - `supportedNonImageMIMETypes` returns a mutable set in [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/MIMETypeRegistry.h#L134), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/MIMETypeRegistry.h#L134) and [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/MIMETypeRegistry.h#L134). SDKs 1–2 use inline metadata ([Sony 1.00](https://www.playstation.com/content/dam/global_pdc/en-us/external-resources/oss/PS5/webkit/WebKit-100.zip), HashTable.h:507–514). Later metadata precedes slots. SDK cutoffs and faults inferred.

## remove | `_ZN7WebCore16MIMETypeRegistry26supportedNonImageMIMETypesEv` | `TkTwUQTXIMA` |
