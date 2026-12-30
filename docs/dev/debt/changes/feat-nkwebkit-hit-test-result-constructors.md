# libSceNKWebKit

## add Functional

- [WebCore HitTestResult default and location constructors](../../../core/libs/prx/libSceNKWebKit/src/HitTestResultConstructors.cpp) (libSceNKWebKit) - the 136-byte layout and invalid inputs have no console verification. The [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/rendering/HitTestResult.h#L157-L168) and [616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestResult.h#L172-L183) fields imply an eight-byte pointer to the node set. The [published constructors](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestResult.cpp#L71-L89) copy the location and its point into the inner frame. Null arguments throw std::invalid_argument. An unreadable location or unwritable result calls GuestFault_nid_no_patch.

## remove | `_ZN7WebCore13HitTestResultC1ERKNS_15HitTestLocationE` | `g5S0kerYDgw` |

## remove | `_ZN7WebCore13HitTestResultC1Ev` | `IfIiHBio398` |

## remove | `_ZN7WebCore13HitTestResultC2ERKNS_15HitTestLocationE` | `mQwyBMwgRRw` |

## remove | `_ZN7WebCore13HitTestResultC2Ev` | `WqDGv5ILjDI` |
