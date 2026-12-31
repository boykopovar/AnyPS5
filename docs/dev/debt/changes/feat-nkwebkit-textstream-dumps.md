# libSceNKWebKit

## add Additional callable exports

- [Editing TextStream dumps](../../../core/libs/prx/libSceNKWebKit/src/WebCoreDump.cpp) (libSceNKWebKit) - console ABI and output are unmeasured. The `VisiblePosition`, `VisibleSelection` and internal `Position` dumps follow the pinned [VisiblePosition.cpp:772-792](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/editing/VisiblePosition.cpp#L772-L792), [VisibleSelection.cpp:737-747](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/editing/VisibleSelection.cpp#L737-L747) and [Position.cpp:1540-1569](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/dom/Position.cpp#L1540-L1569); the `Position`, `VisiblePosition` and `VisibleSelection` layouts are source-derived. Affinity and anchor-type values outside their switches append nothing. Closes when: compared with a console module.

- [WebCore parameter TextStream dump](../../../core/libs/prx/libSceNKWebKit/src/WebCoreDump.cpp) (libSceNKWebKit) - console ABI and output are unmeasured. The `ScrollableAreaParameters` dump follows the pinned [ScrollingCoordinatorTypes.cpp:129-152](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/scrolling/ScrollingCoordinatorTypes.cpp#L129-L152); the 11-byte `ScrollableAreaParameters` layout is source-derived. Closes when: compared with a console module.

- [WebCore object TextStream dumps](../../../core/libs/prx/libSceNKWebKit/src/WebCoreDump.cpp) (libSceNKWebKit) - console ABI and output are unmeasured. The `Vector<unsigned long>` dump is the one of layer IDs in [GraphicsLayer.cpp:1028-1037](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/GraphicsLayer.cpp#L1028-L1037), items with a space between them. `CustomAppearance` names its two backdrops only for titles below 9.00, as 613.1.17 does; 11.x has no such values. `Vector` items are copied and validated through GuestCopyIn before the first append; an unreadable buffer throws. Closes when: compared with a console module.

## change [WTF text builder layouts]

- [WTF text builder layouts](../../../core/libs/prx/libSceNKWebKit/src/WtfTextAbi.hpp) (libSceNKWebKit) - layouts and buffer growth are not checked on a console. Served are `StringBuilder` 24 and `TextStream` 40 bytes, as in 11.x [StringBuilder.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/StringBuilder.h#L123-L126) and 613.1.17, and 40 and 56 bytes, as in [2020](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/StringBuilder.h#L365-L373) and 3.20. The older one has its characters' address at 16; without a buffer the length decides. An empty builder that records overflow, only made in JavaScriptCore, fits both: the title's SDK version decides, 24 bytes from 6.00 on. Without one the bytes behind 24 decide if readable, and a 24-byte one before bytes like an empty older one or an older one emptied of 16-bit text is misread. Closes when: compared with a console module.

## remove | `_ZN7WebCorelsERN3WTF10TextStreamERKNS_15VisiblePositionE` | `at-9g8ayvfA` |

## remove | `_ZN7WebCorelsERN3WTF10TextStreamERKNS_16VisibleSelectionE` | `WsBJZWjWhmc` |

## remove | `_ZN7WebCorelsERN3WTF10TextStreamENS_24ScrollableAreaParametersE` | `vrqGZr3Opv8` |
