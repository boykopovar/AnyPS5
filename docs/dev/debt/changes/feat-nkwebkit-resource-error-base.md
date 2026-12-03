# libSceNKWebKit

## add Unknown function info

- [WebCore::ResourceErrorBase exports](../../../core/libs/prx/libSceNKWebKit/src/ResourceError.cpp) - not compared with a console module. On main's 80-byte layout in [ResourceErrorAbi.hpp](../../../core/libs/prx/libSceNKWebKit/src/ResourceErrorAbi.hpp), `isolatedCopy` returns one owned reference per raw `StringImpl` pointer. `setType` and `isolatedCopy` follow [ResourceErrorBase.cpp:43-69](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ResourceErrorBase.cpp#L43-L69). Curl `ResourceError` does not shadow `platformLazyInit`, so `isolatedCopy` skips the no-op `lazyInit` call, and it leaves `m_isSanitized` unset [ResourceErrorCurl.cpp:51-54](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/curl/ResourceErrorCurl.cpp#L51-L54). Null `this` throws for both. Closes when: compared with a console module.

## remove | `_ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE` | `O9YsW44maCs` |

## remove | `_ZNK7WebCore17ResourceErrorBase12isolatedCopyEv` | `RIXLOUDwuUg` |
