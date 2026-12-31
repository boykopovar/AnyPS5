# libSceNKWebKit

## add Functional

- [WebCore::MediaElementSession behavior restrictions](../../../core/libs/prx/libSceNKWebKit/src/FieldGetters.cpp) (libSceNKWebKit) - not compared with a console module: `addBehaviorRestriction` and `removeBehaviorRestriction` update the 32-bit `m_restrictions` mask at offset `0x38` matching `behaviorRestrictions()`. `OverrideUserGestureRequirementForMainContent` (`1<<12`) in add and `RequireUserGestureToControlControlsManager` (`1<<13`) in remove call `NotImplemented_nid_no_patch` because timer/page side effects are unmodelled. `allowsPictureInPicture` and `updateMediaUsageIfChanged` still throw. Closes when: compared with a console module.

## remove | `_ZN7WebCore19MediaElementSession22addBehaviorRestrictionEj` | `IMMFx7XRySI` |

## remove | `_ZN7WebCore19MediaElementSession25removeBehaviorRestrictionEj` | `Cmmtdh--N9s` |
