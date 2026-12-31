# libSceNKWebKit

## add Functional

- [Live ranges](../../../core/libs/prx/libSceNKWebKit/src/LiveRangeExports.cpp) (libSceNKWebKit) - `WebCore::Range` works for programs from 6.00 to 8.60 and without a version. For all others each call throws: a range has 64 bytes and no virtual table below 6.00 and 88 bytes from 9.00 on, and the documents exist for 613.1.17 only. `makeSimpleRange` of a pointer and `makeRangeSelectingNode` are known from the 3.20 image only; they answer for 6.00 to 8.60, whose published source still exports both, so a 3.20 program gets a stop. As in WebKit nothing has a lock: a range, its nodes and the ranges of a document may be used on the main run loop only.
- [Updates of live ranges](../../../core/libs/prx/libSceNKWebKit/src/DomLiveRange.cpp) (libSceNKWebKit) - ranges follow removed nodes, taken children and a tree that changes its document. Open: the updates for text that is inserted, removed, merged or split and for children that a script or a program adds or removes (`textInserted`, `textRemoved`, `textNodesMerged`, `textNodeSplit` and `nodeChildrenChanged` of [Range.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Range.cpp)). No export makes such a change yet; one that does has to update the ranges, or their offsets go stale without a stop.
- [Live ranges of a selection](../../../core/libs/prx/libSceNKWebKit/src/DomLiveRange.cpp) (libSceNKWebKit) - open: the selection of a frame is not ported, so `collapse`, `selectNode`, `selectNodeContents` and the four functions that set an end before or after a node throw for a range that is marked as part of one (`WebCore::FrameSelection::updateFromAssociatedLiveRange`), before they change it. Nothing here marks a range.

## remove `_ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE`

## remove `_ZN7WebCore15makeSimpleRangeERKNS_5RangeE`

## remove `_ZN7WebCore5Range10selectNodeERNS_4NodeE`

## remove `_ZN7WebCore5Range11setEndAfterERNS_4NodeE`

## remove `_ZN7WebCore5Range12setEndBeforeERNS_4NodeE`

## remove `_ZN7WebCore5Range13setStartAfterERNS_4NodeE`

## remove `_ZN7WebCore5Range14isPointInRangeERNS_4NodeEj`

## remove `_ZN7WebCore5Range14setStartBeforeERNS_4NodeE`

## remove `_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE`

## remove `_ZN7WebCore5Range6createERNS_8DocumentE`

## remove `_ZN7WebCore5Range8collapseEb`

## remove `_ZN7WebCore5RangeD1Ev`

## remove `_ZN7WebCore5RangeD2Ev`

## remove `_ZN7WebCore8Document11createRangeEv`

## remove `_ZNK7WebCore5Range10cloneRangeEv`

## remove `_ZNK7WebCore5Range11compareNodeERNS_4NodeE`

## remove `_ZNK7WebCore5Range12comparePointERNS_4NodeEj`

## remove `_ZNK7WebCore5Range14intersectsNodeERNS_4NodeE`

## remove `_ZNK7WebCore5Range8toStringEv`
