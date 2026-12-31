# libSceJsc

## add Functional

- [WTF::StringView::GraphemeClusters::Iterator::operator!=](../../../core/libs/prx/libSceJsc/src/WtfGraphemeClusters.cpp) (libSceJsc) - Compares only the index. For positive SDKs below 6, [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/text/StringView.cpp#L163-L220) references a view with index at 24. SDK zero and 6 onward use the [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/StringView.cpp#L164-L221) inline view with index at 32. Serving this NID on 616 assumes the inverse of equality. Closes when: console comparisons confirm layouts, SDK boundary and NID behavior.

## remove | `_ZNK3WTF10StringView16GraphemeClusters8IteratorneERKS2_` | `vFWzXVdtsvk` |
