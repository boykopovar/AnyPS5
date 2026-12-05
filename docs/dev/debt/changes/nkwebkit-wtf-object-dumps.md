# libSceNKWebKit

## add Functional

- [BitVector, Thread, MetaAllocatorHandle and PlatformTimeRanges dump](../../../core/libs/prx/libSceNKWebKit/src/WtfObjectDumps.cpp) (libSceNKWebKit) - not compared with a console module and no title was seen calling them. They follow the pinned [BitVector.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/BitVector.cpp#L276-L280), [Threading.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Threading.cpp#L473-L476), [MetaAllocator.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MetaAllocator.cpp#L122-L125) and [PlatformTimeRanges.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/PlatformTimeRanges.cpp#L328-L335). A `BitVector` holding a hash-table empty or deleted marker throws.

## remove | `_ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE` | `BPh+itev3WQ` |

## remove | `_ZNK3WTF6Thread4dumpERNS_11PrintStreamE` | `IEIydcJjkbo` |

## remove | `_ZNK3WTF9BitVector4dumpERNS_11PrintStreamE` | `o2Z-He35x8w` |

## remove | `_ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE` | `PeTaOgXASCo` |
