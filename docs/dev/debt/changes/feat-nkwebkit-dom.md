# libSceNKWebKit

## add Functional

- [Document exports that need a frame](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - open, so they stay in the export table: `topDocument`, `isRunningUserScripts`, `setAsRunningUserScripts`, `setNeedsDOMWindowResizeEvent`, `viewportArguments`, `contentType`, `lastModified`, `designMode` and `activeElement` throw when the document has a frame, as do `completeURL` and `setDocumentURI` ([DocumentUrlExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentUrlExports.cpp)), `accessSVGExtensions` and a task posted with `postTask` ([DocumentRegistryExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentRegistryExports.cpp)). `contentType` and `lastModified` first use an override. `activeElement` also throws when an element has the focus.
- [WebCore::Document::styleRecalcCount](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - reads the counter at its place in the program's WebKit: `0x7fc` below system version 6.00, `0x898` from 6.00 to 8.60, `0xae0` from 9.00 on. Only `0x898` was measured, in the `libSceNKWebKit.sprx` with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d`. Other entries call that module 11.00, but its 164 measured offsets all fit the headers [Sony published](https://www.playstation.com/en-us/oss/ps5/webkit/) for 6.00 to 8.00, and only 88 fit those for 11.00, so no 11.00 program loses a measured value. The other two places come from compiling Sony's 3.00 and 11.00 headers. Programs below 3.00 get `0x7fc` too: their WebKit is 608.1.48, whose `Document.h` was not compared. Nothing calculates styles yet, so it throws for the document of a loaded page. Closes when: the unmeasured places are compared with console modules.
- [Document exports that need a decoder or event targets](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - open in the same way: `setCharset`, `characterSetWithUTF8Fallback`, `displayStringModifiedByEncoding` and `completeURL` without forced UTF-8 throw when the document has a text decoder, `wheelEventHandlerCount` when it has wheel event targets. Nothing creates either yet.

## remove `_ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE`

## remove `_ZN7WebCore8Document16setXMLStandaloneEb`

## remove `_ZN7WebCore8Document24setShouldCreateRenderersEb`

## remove `_ZN7WebCore8Document25startTrackingStyleRecalcsEv`

## remove `_ZN7WebCore8Document56hasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE`

## remove `_ZN7WebCore8Document59setHasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE`

## remove `_ZNK7WebCore8Document10alinkColorEv`

## remove `_ZNK7WebCore8Document10vlinkColorEv`

## remove `_ZNK7WebCore8Document20linkColorForBindingsEv`

## remove `_ZNK7WebCore8Document29originIdentifierForPasteboardEv`

## remove `_ZNK7WebCore8Document3dirEv`

## remove `_ZNK7WebCore8Document6domainEv`

## remove `_ZNK7WebCore8Document7bgColorEv`
