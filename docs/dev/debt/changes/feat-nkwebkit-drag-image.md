# libSceNKWebKit

## add Functional

- [WebCore::DragImage](../../../core/libs/prx/libSceNKWebKit/src/DragImage.cpp) - console ABI is unmeasured. Titles from 9.00 on get the 200-byte Cairo variant of 616.1.27, engagement after payload, index after union. Titles below 3.00 stop by name: the [Path](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/platform/graphics/Path.h) inside is a single pointer in 608.1.48. Special members follow [DragImage.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/DragImage.cpp#L247-L279); destruction derefs the surface through `libcairo`'s `cairo_surface_destroy`. Destructor and assignment throw for a non-null `Image` or a held `PathImpl`, whose deref is unmodeled; null and unreachable objects throw where WebKit faults. Closes when: compared with a console module.
- [WebCore::DragImage from 3.00 to 8.60](../../../core/libs/prx/libSceNKWebKit/src/DragImageBefore9.cpp) (libSceNKWebKit) - not compared with a console module. Titles of 6.00 to 8.60 get the 184 bytes of 613.1.17 ([DragImage.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/DragImage.cpp#L247-L279)), titles of 3.00 to 5.50 the 168 bytes of 610.2.8 ([DragImage.h](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/DragImage.h)), whose optional values have the flag in front. In both a move takes over the surface but copies the indicator data and the path, so the source keeps both. For an `Image` the constructor takes a reference; destructor and assignment throw, as the release is not modeled. A move from an indicator color whose reference count cannot be written calls `GuestFault_nid_no_patch`. Closes when: compared with a console module.

## remove | `_ZN7WebCore9DragImageC1EOS0_` | `Gblk9Tyt0B0` |

## remove | `_ZN7WebCore9DragImageC1Ev` | `qAqfKFQJNFk` |

## remove | `_ZN7WebCore9DragImageC2EOS0_` | `kl03klwNnE0` |

## remove | `_ZN7WebCore9DragImageC2Ev` | `mWHQR9TI4wQ` |

## remove | `_ZN7WebCore9DragImageD1Ev` | `0jsZGfvAN3g` |

## remove | `_ZN7WebCore9DragImageD2Ev` | `g2fw8kXx2IU` |

## remove | `_ZN7WebCore9DragImageaSEOS0_` | `jRX3E9YPAyk` |
