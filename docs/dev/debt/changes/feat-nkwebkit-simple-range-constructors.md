# libSceNKWebKit

## add Functional

- [WebCore::SimpleRange constructors](../../../core/libs/prx/libSceNKWebKit/src/DomRange.cpp) follow 613 [point](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/BoundaryPoint.h#L32-L36) and [range](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SimpleRange.h#L32-L39) layouts, [constructors](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SimpleRange.cpp#L37-L47) and [WTF::Ref](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/Ref.h#L70-L136). Copies retain shared nodes twice. A move clears the source pointers and preserves their offsets. Points must own live nodes. Other versions, invalid storage, empty points and moving the same point twice throw. Closes when: guest ownership and error behavior are checked on hardware and the other DOM layouts are available.

## remove | `_ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_` | `Yh3Q1rMIGXo` |

## remove | `_ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_` | `qrmirrWJQR8` |

## remove | `_ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_` | `4vKq7BQr9Og` |

## remove | `_ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_` | `PtI6Z08-raU` |
