# libSceNKWebKit

## add Functional

- [Document exports that need a frame](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - open, so they stay in the export table: `topDocument`, `isRunningUserScripts`, `setAsRunningUserScripts`, `setNeedsDOMWindowResizeEvent`, `viewportArguments`, `contentType`, `lastModified`, `designMode` and `activeElement` throw when the document has a frame, as do `completeURL` and `setDocumentURI` ([DocumentUrlExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentUrlExports.cpp)), `accessSVGExtensions` and a task posted with `postTask` ([DocumentRegistryExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentRegistryExports.cpp)). `contentType` and `lastModified` first use an override, and `designMode` asks the frame only while the mode is inherited. `activeElement` also throws when an element has the focus.
- [WebCore::Document::styleRecalcCount](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - reads the counter at its place in the program's WebKit: `0x7fc` below system version 6.00, `0x898` from 6.00 to 8.60 and without a version, `0xae0` from 9.00 on. Only `0x898` was measured, in the `libSceNKWebKit.sprx` with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d`. Other entries call that module 11.00, but its 164 measured offsets all fit the headers [Sony published](https://www.playstation.com/en-us/oss/ps5/webkit/) for 6.00 to 8.00, and only 88 fit those for 11.00, so no 11.00 program loses a measured value. The other two places come from compiling Sony's 3.00 and 11.00 headers. Programs below 3.00 get `0x7fc` too: their WebKit is 608.1.48, whose `Document.h` was not compared. Nothing calculates styles yet, so it throws for the document of a loaded page. Closes when: the unmeasured places are compared with console modules.
- [Document exports that need a decoder or event targets](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - open in the same way: `setCharset`, `characterSetWithUTF8Fallback`, `displayStringModifiedByEncoding` and `completeURL` without forced UTF-8 throw when the document has a text decoder, `wheelEventHandlerCount` when it has wheel event targets. Nothing creates either yet.
- [Document state set by elements](../../../core/libs/prx/libSceNKWebKit/src/DocumentMetadata.cpp) (libSceNKWebKit) - only `<base>`, `<meta name=viewport>` and `<meta http-equiv=content-language>` change the document; a response's `Content-Language` header is ignored. Exports whose answer another element would change throw: `completeURL`, `absoluteLinkURL` and `getURLAttribute` when a `<base>` follows a content security policy `<meta>`, `wheelEventHandlerCount` after an `onwheel` or `onmousewheel` attribute, `svgExtensions` and `accessSVGExtensions` when the document has created an SVG element. The other `<meta>` names (referrer, theme colour, colour scheme, default style, DNS prefetch) do nothing; no finished export reads them. Settings are not read here, the console's values count: `data:` and `javascript:` base addresses are refused (`WebPreferencesPlayStation.cpp` in WebKit-800.zip from [Sony's page](https://www.playstation.com/en-us/oss/ps5/webkit/)) and `viewport-fit` is read.
- [Document registry exports](../../../core/libs/prx/libSceNKWebKit/src/DocumentRegistryExports.cpp) (libSceNKWebKit) - `allDocuments` and `allDocumentsMap` throw for programs below 6.00 and from 9.00 on, whose documents have another layout. Here they list the documents of loaded pages, each from the moment it is read and in WebKit from the commit. The load call reads it on the main thread, so two are listed right after a second load call; a load from another thread is read later, by the main run loop. On a console those are in the web process, so the lists of the program itself are empty there. `svgExtensions` and `fgColor` are known from the 3.20 image only; they answer for 6.00 to 8.60 and without a version, so a 3.20 program gets a stop.
- [Documents of loaded pages](../../../core/libs/prx/libSceNKWebKit/src/DocumentReader.cpp) (libSceNKWebKit) - have no frame, loader or decoder, unlike in WebKit. What the load knows is kept, so `contentType` (`text/html` once the page has left the document), `characterSetWithUTF8Fallback`, `completeURL`, `domain` and `originIdentifierForPasteboard` answer as in 613.1.17; the last two throw for a `blob:` page. `activeElement`, `setCharset`, `setNeedsDOMWindowResizeEvent`, `styleRecalcCount` and `accessSVGExtensions` depend on focus, decoder, layout or the visible page and throw, also after the page has left; WebKit answers then. `<input>`, `<audio>` and `<video>` have the size of their upstream class, but its own members stay zero: the seven `HTMLInputElement` exports that ask the input type, such as `files`, throw, and `networkState` and `error` answer as before a load. A blank `src` on `<audio>` or `<video>` is a failed load there, so from 6.00 to 8.60 it stops the page load.

## remove `_ZN7WebCore8Document12allDocumentsEv`

## remove `_ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE`

## remove `_ZN7WebCore8Document15allDocumentsMapEv`

## remove `_ZN7WebCore8Document16setXMLStandaloneEb`

## remove `_ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE`

## remove `_ZN7WebCore8Document24setShouldCreateRenderersEb`

## remove `_ZN7WebCore8Document25startTrackingStyleRecalcsEv`

## remove `_ZN7WebCore8Document27removeMediaCanStartListenerERNS_21MediaCanStartListenerE`

## remove `_ZN7WebCore8Document56hasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE`

## remove `_ZN7WebCore8Document59setHasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE`

## remove `_ZNK7WebCore8Document10alinkColorEv`

## remove `_ZNK7WebCore8Document10vlinkColorEv`

## remove `_ZNK7WebCore8Document20linkColorForBindingsEv`

## remove `_ZNK7WebCore8Document29originIdentifierForPasteboardEv`

## remove `_ZNK7WebCore8Document3dirEv`

## remove `_ZNK7WebCore8Document6domainEv`

## remove `_ZNK7WebCore8Document7bgColorEv`
