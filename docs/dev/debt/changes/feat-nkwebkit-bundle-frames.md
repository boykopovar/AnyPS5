# libSceNKWebKit

## add Functional

- [WKBundleFrame tree, address and load state queries](../../../core/libs/prx/libSceNKWebKit/src/BundleFrameTree.cpp) (libSceNKWebKit) - no export creates a `WKBundleFrame`, so no title sees these values yet. The results follow the pinned [WKBundleFrame.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/WebProcess/InjectedBundle/API/c/WKBundleFrame.cpp) and [WebFrame.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/WebProcess/WebPage/WebFrame.cpp) and are not compared with a console module. `WKBundleFrameStopLoading` throws for a frame that is loading or has one loading below it, and `WKBundleFrameForJavaScriptContext` returns null for every context because none has a DOM window as its global object; a null context is a guest fault. Detaching a frame resets only these values. Closes when: the injected bundle page creates its frames and a load can be stopped.

## remove `WKBundleFrameCopyChildFrames` | `OfwgHjJZyGo`

## remove `WKBundleFrameCopyName` | `HfwSYBY9ybg`

## remove `WKBundleFrameCopyProvisionalURL` | `pK81BVjswyQ`

## remove `WKBundleFrameCopySecurityOrigin` | `-s98d979pPQ`

## remove `WKBundleFrameCopyURL` | `xoaQMJQ9JFg`

## remove `WKBundleFrameForJavaScriptContext` | `26sRl2nNXaE`

## remove `WKBundleFrameGetFrameLoadState` | `jB0PrHhQOZ8`

## remove `WKBundleFrameGetPage` | `P8y9OgqOGts`

## remove `WKBundleFrameGetParentFrame` | `v2hk1-AZ06A`

## remove `WKBundleFrameGetPendingUnloadCount` | `4ZQbnnW1z+Q`

## remove `WKBundleFrameIsMainFrame` | `GJ+VEmIdxUQ`

## remove `WKBundleFrameStopLoading` | `6yYwCC3Gfmo`
