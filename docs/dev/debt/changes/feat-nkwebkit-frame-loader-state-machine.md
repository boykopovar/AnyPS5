# libSceNKWebKit

## add Functional

- [WebCore::FrameLoaderStateMachine queries](../../../core/libs/prx/libSceNKWebKit/src/FrameLoaderStateMachine.cpp) (libSceNKWebKit) - the four predicates read a single 32-bit state at offset zero, inferred from [FrameLoaderStateMachine.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/loader/FrameLoaderStateMachine.h#L37-L64). The header and [predicates](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/loader/FrameLoaderStateMachine.cpp#L42-L65) match WebKit 610 and 613. Null or unreadable objects throw. Closes when: a console comparison confirms the state layout and invalid-pointer behavior.

## remove | `_ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv` | `YAoMMSxEIkE` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv` | `mUNgfT4aGQs` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv` | `1Zy6+G3PD0M` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv` | `CeSQvxUUIYs` |
