# libSceNKWebKit

## add Functional

- [WebCore::BackForwardItemIdentifier::isValid](../../../core/libs/prx/libSceNKWebKit/src/HistoryItem.cpp) (libSceNKWebKit) - The [legacy pair](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/history/BackForwardItemIdentifier.h#L35-L119) stores process before item. Its [predicate](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/history/BackForwardItemIdentifier.cpp#L31-L34) rejects the empty pair and deleted process marker. 608 lacks this method and 616 reverses the words in a different type. Current HistoryItem constructors copy the pair unchanged but their 280-byte object and flag offsets may differ from 613. Null or unreadable identifiers throw. Closes when: console tests confirm pair order, markers, pointer errors and the containing layout.
