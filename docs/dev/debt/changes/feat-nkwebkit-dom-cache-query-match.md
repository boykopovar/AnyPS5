# libSceNKWebKit

## add Functional

- [DOMCacheEngine::queryCacheMatch](../../../core/libs/prx/libSceNKWebKit/src/DOMCacheEngine.cpp) (libSceNKWebKit) - both overloads, not compared with a console module. The one taking a cached request and response is in the 11.x inventory and reads requests in the form of the program's version of WebKit; the one taking a URL and a map of stored headers is only in the 3.20 inventory and reads a 3.20 request. Both follow `DOMCacheEngine.cpp`, whose logic is the same in the two sources. The URL work goes through the `URL` exports of this library. Null arguments throw `std::invalid_argument` where the source dereferences them. Other pointers are not checked: an unreadable argument, or a request in read-only memory whose "updated" mark is not set, faults instead of stopping by name. Closes when: compared with a console module, and the arguments are read and written through checked guest copies.

## remove `_ZN7WebCore14DOMCacheEngine15queryCacheMatchERKNS_15ResourceRequestES3_RKNS_16ResourceResponseERKNS_17CacheQueryOptionsE`
