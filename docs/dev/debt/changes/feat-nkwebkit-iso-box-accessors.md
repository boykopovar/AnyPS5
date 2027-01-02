# libSceNKWebKit

## add Functional

- [ISO box accessors](../../../core/libs/prx/libSceNKWebKit/src/IsoBoxAccessors.cpp) (libSceNKWebKit) - not compared with a console module. The field offsets of `ISOBox`, `ISOFullBox`, `ISOTrackEncryptionBox`, `ISOProtectionSystemSpecificHeaderBox` and `ISOWebVTTCue` follow the 613.1.17 [ISOBox.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/iso/ISOBox.h) and its subclasses, measured with `offsetof` on a Linux build of those headers; `std::optional<int8_t>` is read as the value byte then the engaged byte. Vector getters return copies on the guest heap with capacity equal to size, as WTF's copy constructor does, `keyIDs` copying each key ID. A null object throws. Constructors, destructors and parsing of `ISOTrackEncryptionBox` and `ISOProtectionSystemSpecificHeaderBox` stay placeholders.

## remove | `_ZNK7WebCore21ISOTrackEncryptionBox10defaultKIDEv` | `yBSbIidwuO0` |

## remove | `_ZNK7WebCore21ISOTrackEncryptionBox17defaultConstantIVEv` | `JqeGWVkKzPY` |

## remove | `_ZNK7WebCore21ISOTrackEncryptionBox18defaultIsProtectedEv` | `5D2GzAMcjL4` |

## remove | `_ZNK7WebCore21ISOTrackEncryptionBox22defaultPerSampleIVSizeEv` | `qtSwAppE7YY` |

## remove | `_ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox4dataEv` | `xpYOrYjAoUc` |

## remove | `_ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox6keyIDsEv` | `xpSP40U+pqc` |

## remove | `_ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox8systemIDEv` | `Gi7XC+1X+8o` |
