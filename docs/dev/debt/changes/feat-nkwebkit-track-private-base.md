# libSceNKWebKit

## add Functional

- [WebCore::TrackPrivateBase](../../../core/libs/prx/libSceNKWebKit/src/TrackPrivateBase.cpp) (libSceNKWebKit) - not compared with a console module: `D1` delegates to the existing no-op `D2` base destructor, and `D0` calls `D1` followed by `WTF::fastFree` matching `ForwardExports.cpp`. `willBeRemoved` still throws because `TrackPrivateBaseClient` is not modelled. Closes when: compared with a console module.

## remove | `_ZN7WebCore16TrackPrivateBaseD0Ev` | `s1DS0Vvz-18` |

## remove | `_ZN7WebCore16TrackPrivateBaseD1Ev` | `tXwdR3KKGTY` |
