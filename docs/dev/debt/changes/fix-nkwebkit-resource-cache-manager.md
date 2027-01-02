# libSceNKWebKit

## change [Resource cache manager cache clearance operations]

- [WKResourceCacheManager](../../../core/libs/prx/libSceNKWebKit/src/ResourceCacheManager.cpp) (libSceNKWebKit) - `WKResourceCacheManagerClearCacheForAllOrigins`, `WKResourceCacheManagerClearCacheForOrigin` and `WKResourceCacheManagerGetCacheOrigins` do nothing and the origins callback is never called, as in [WKResourceCacheManager.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/API/C/WKResourceCacheManager.cpp) of upstream 613.1.17; the texts of 610.2.2 and 616.1.27 are the same. Not compared with a console module. Closes when: compared with a console module.
