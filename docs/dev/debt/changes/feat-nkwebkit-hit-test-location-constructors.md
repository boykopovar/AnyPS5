# libSceNKWebKit

## add Functional

- [HitTestLocation default and copy constructors](../../../core/libs/prx/libSceNKWebKit/src/HitTestLocationConstructors.cpp) (libSceNKWebKit) - the [610 header](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/rendering/HitTestLocation.h#L71-L78) uses an IntRect where 613 and [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestLocation.h#L69-L76) use a LayoutRect. Both occupy 16 bytes. The default constructor zeros the geometry and sets only isRectilinear. Both constructors write the first 66 bytes of the inferred 68-byte object and leave tail padding alone. Null arguments throw std::invalid_argument. A nonnull unreadable source or unwritable destination calls GuestFault_nid_no_patch. Layout, padding and invalid pointer behavior are unmeasured on a console.

## remove | `_ZN7WebCore15HitTestLocationC1ERKS0_` | `WaA+akXnqK4` |

## remove | `_ZN7WebCore15HitTestLocationC1Ev` | `FtC9uKqXDjg` |

## remove | `_ZN7WebCore15HitTestLocationC2ERKS0_` | `oliwAKLVWgM` |

## remove | `_ZN7WebCore15HitTestLocationC2Ev` | `7rCiCCIa8Jo` |
