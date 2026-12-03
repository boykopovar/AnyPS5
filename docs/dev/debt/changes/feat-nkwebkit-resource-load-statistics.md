# libSceNKWebKit

## add Functional

- [WebCore::ResourceLoadStatistics](../../../core/libs/prx/libSceNKWebKit/src/ResourceLoadStatistics.cpp) (libSceNKWebKit) - not compared with a console module. `merge`, `decode`, `encode` and `toString` follow pinned [ResourceLoadStatistics.cpp:89–564](https://github.com/WebKit/WebKit/blob/9d2532291ea8c8182d78314fc3da10baa9d4a639/Source/WebCore/loader/ResourceLoadStatistics.cpp#L89-L564), with the registrable-domain sets using the pinned [HashTable.h:867–943](https://github.com/WebKit/WebKit/blob/9d2532291ea8c8182d78314fc3da10baa9d4a639/Source/WTF/wtf/HashTable.h#L867-L943) `add` and `rehash` 1248–1287. The struct omits the WEB_API_STATISTICS members, which are only defined for Cocoa. The `merge` domain assertion is treated as disabled, `decodeObjects`' discarded `Vector<String>` is not materialized, and an empty decoded domain becomes a fresh `nullOrigin` string rather than the static literal. Closes when: compared with a console module.

## remove | `_ZN7WebCore22ResourceLoadStatistics5mergeERKS0_` | `Abv1Cb-pj2w` |

## remove | `_ZN7WebCore22ResourceLoadStatistics6decodeERNS_12KeyedDecoderEj` | `9D40kL7Jyes` |

## remove | `_ZNK7WebCore22ResourceLoadStatistics6encodeERNS_12KeyedEncoderE` | `eFrm70bYHn0` |

## remove | `_ZNK7WebCore22ResourceLoadStatistics8toStringEv` | `Vffv7VcV358` |
