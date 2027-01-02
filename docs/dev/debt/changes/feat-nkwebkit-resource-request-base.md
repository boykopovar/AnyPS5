# libSceNKWebKit

## change [WebCore::ResourceRequestBase]

- [WebCore::ResourceRequestBase](../../../core/libs/prx/libSceNKWebKit/src/ResourceRequest.cpp) (libSceNKWebKit) - not compared with a console module. The layout follows the program's version: from 9.00 on `ResourceRequestAbi.hpp` after [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ResourceRequestBase.h), below that and without a version `LegacyResourceRequestAbi.hpp` after 2020 and [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceRequestBase.h). `httpBody` is a plain pointer below 9.00. Updating a request only sets its mark, as the functions in the curl [ResourceRequest.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/curl/ResourceRequest.h#L70-L73) are empty in all three sources. Closes when: compared with a console module.

## add Functional

- [WebCore::ResourceRequestBase cache partition](../../../core/libs/prx/libSceNKWebKit/src/ResourceRequest.cpp) (libSceNKWebKit) - `setCachePartition` is a no-op that does not touch its arguments, assuming `ENABLE(CACHE_PARTITIONING)` is 0 as everywhere outside [PlatformEnableCocoa.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PlatformEnableCocoa.h). `partitionName` takes the `ENABLE(PUBLIC_SUFFIX_LIST)` branch of [ResourceRequestBase.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ResourceRequestBase.cpp#L812-L828), the top privately controlled domain or the empty string: that option is on by default and the module exports `topPrivatelyControlledDomain`, which exists only with it. The console values are unverified; no export reads `m_cachePartition`. Closes when: compared with a console module.
- [WebCore::ResourceRequestBase credentials and referrer](../../../core/libs/prx/libSceNKWebKit/src/ResourceRequest.cpp) (libSceNKWebKit) - `removeCredentials`, `setHTTPReferrer` over 4096 code units and `setExistingHTTPReferrerToOriginString` follow 11.x [ResourceRequestBase.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ResourceRequestBase.cpp) and [SecurityPolicy.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/SecurityPolicy.cpp) through our URL parser and `SecurityOrigin`, below 6.00 without the final `/` as in [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/ResourceRequestBase.cpp#L396); not compared with a console module. A `blob:` referrer throws, as `SecurityOrigin::create` does. Closes when: compared with a console module.

## remove | `_ZN7WebCore19ResourceRequestBase12clearPurposeEv` | `gwVFNCkuOQk` |

## remove | `_ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE` | `1ULaJ4WPLtI` |

## remove | `_ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv` | `ZjGWQIfLDE4` |

## remove | `_ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE` | `bXhOOnwplgg` |

## remove | `_ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE` | `vLOl08NCj+0` |

## remove | `_ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE` | `cJokY6wAIvA` |

## remove | `_ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv` | `3hl+3pWsRNY` |

## remove | `_ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_` | `XMPmjIgxBPc` |

## remove | `_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_` | `-swGGmA0SP8` |

## remove | `_ZNK7WebCore19ResourceRequestBase12isolatedCopyEv` | `FnhAa5JKqhE` |

## remove | `_ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv` | `3Yr1O6r-8ms` |

## remove | `_ZNK7WebCore19ResourceRequestBase8httpBodyEv` | `pLh4waaqW7c` |

## remove | `_ZNK7WebCore19ResourceRequestBase9hasUploadEv` | `9aGME3ZvhCY` |
