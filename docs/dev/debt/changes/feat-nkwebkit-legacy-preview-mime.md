# libSceNKWebKit

## add Functional

- [System preview MIME sets](../../../core/libs/prx/libSceNKWebKit/src/Mime.cpp) (libSceNKWebKit) - `systemPreviewMIMETypes` still throws for SDK 6.00 onward and an unspecified SDK. Those releases use a different USD export in [Sony’s WebKit sources](https://www.playstation.com/en-us/oss/ps5/webkit/). Earlier builds borrow a static HashSet, with inline metadata and three entries before 3.00 and a prefix and four entries from 3.00. The 3.00 archive covers 3.20 and has `model/vnd.reality` at MIMETypeRegistry.cpp:690. The SDK mapping and ABI are unmeasured on a console. Closes when: compared with loaded console modules.
