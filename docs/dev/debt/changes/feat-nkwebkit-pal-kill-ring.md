# libSceNKWebKit

## add Functional

- [PAL::KillRing::yank](../../../core/libs/prx/libSceNKWebKit/src/PalKillRing.cpp) (libSceNKWebKit) - not compared with a console module. Follows the non-Mac definition in pinned [KillRing.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/PAL/pal/text/KillRing.cpp#L29-L56), which the PlayStation port builds ([PlatformPlayStation.cmake](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/PAL/pal/PlatformPlayStation.cmake#L7)): `yank` returns a null `String`, because the other four KillRing members (now answered on main as empty exports) never store text. Closes when: compared with a console module.

## remove | `_ZN3PAL8KillRing4yankEv` | `0zIN2tg-XUM` |
