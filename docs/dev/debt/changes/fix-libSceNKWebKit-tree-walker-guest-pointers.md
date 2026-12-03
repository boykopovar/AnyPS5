# libSceNKWebKit

## add Unknown function info

- [WebCore::TreeWalker guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/TreeWalker.cpp) (libSceNKWebKit) - `setCurrentNode`, `parentNode`, `firstChild`, `lastChild`, `previousSibling`, `nextSibling`, `previousNode`, and `nextNode` validate guest `TreeWalker`, `ExceptionOrNode`, `Node`, `ContainerNode`, `NodeFilter`, and vtable/callback pointers through `GuestCopyIn`, `GuestCopyOut`, `GuestArena::HostWrite`, and executable-address checks before reading, mutating refcounts, or invoking callbacks, throwing `std::invalid_argument` on unreadable, unwritable, non-executable, or overflowing/underflowing guest state while preserving `errno`; console behavior for invalid pointers is unverified.
