# libSceNKWebKit

## add Functional

- [WKBundlePage user scripts and style sheets](../../../core/libs/prx/libSceNKWebKit/src/BundlePageUserContent.cpp) (libSceNKWebKit) - `WKBundlePageAddUserScript`, `WKBundlePageAddUserScriptInWorld` and `WKBundlePageAddUserStyleSheet` store the content on the page, but no export creates a `WKBundlePage` and nothing injects the stored content into a document yet. The stored values follow the pinned [WebPage.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/WebProcess/WebPage/WebPage.cpp) and are not compared with a console module. Closes when: the injected bundle page exists and runs its user content.
- [WKBundlePageCanHandleRequest](../../../core/libs/prx/libSceNKWebKit/src/BundlePageMime.cpp) (libSceNKWebKit) - a scheme registered with `WKContextRegisterURLSchemeAsEmptyDocument` stays in the context and is not seen here, where the console forwards it to the web process; schemes registered through `LegacySchemeRegistry` are seen. Not compared with a console module. Closes when: the context forwards its schemes.
- [WKBundle JavaScript helpers](../../../core/libs/prx/libSceNKWebKit/src/BundleJavaScript.cpp) (libSceNKWebKit) - not compared with a console module. `WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging` collects on the calling thread before it returns, also when told not to wait, so finalizers run there and not on a second thread. `WKBundleNodeHandleCreate` returns null for every object because no JavaScript object wraps a DOM node. A null object there, and a null context or anything but an unshared `Uint8Array` in `WKBundleCreateWKDataFromUInt8Array`, are guest faults. Closes when: the injected bundle has DOM wrappers.
- [WKBundleNodeHandle render and button rectangles](../../../core/libs/prx/libSceNKWebKit/src/BundleNodeHandleElementBounds.cpp) (libSceNKWebKit) - `WKBundleNodeHandleGetRenderRect` and `WKBundleNodeHandleGetHTMLInputElementAutoFillButtonBounds` return an empty rectangle and leave `isReplaced` unwritten, as the stubs in the pinned [WKBundleNodeHandle.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/WebProcess/InjectedBundle/API/c/WKBundleNodeHandle.cpp) do. Not compared with a console module. Closes when: a console run confirms it.

## remove `WKAccessibilityEnhancedAccessibilityEnabled` | `b5bQfU9tUKo`

## remove `WKBundleCreateWKDataFromUInt8Array` | `IOaozfGUAFI`

## remove `WKBundleGarbageCollectJavaScriptObjects` | `vNNCUDOFpFY`

## remove `WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging` | `aus1pUvQ7ts`

## remove `WKBundleNodeHandleCreate` | `QJxnRATldPc`

## remove `WKBundleNodeHandleGetHTMLInputElementAutoFillButtonBounds` | `hjt6ZGKuEfo`

## remove `WKBundleNodeHandleGetRenderRect` | `TBGBVDzPzh0`

## remove `WKBundlePageAddUserScript` | `EizhQNDGt8o`

## remove `WKBundlePageAddUserScriptInWorld` | `12tIV7cplJA`

## remove `WKBundlePageAddUserStyleSheet` | `RRYOPpBTMmg`

## remove `WKBundlePageCanHandleRequest` | `x5Ab8Um6X3k`

## remove `_ZN7WebCore13AXObjectCache37setEnhancedUserInterfaceAccessibilityEb` | `KOxWYkiprIY`
