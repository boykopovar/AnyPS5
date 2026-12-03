# libSceNKWebKit

## add Unknown function info

- [WebCore::TreeWalker guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/TreeWalker.cpp) (libSceNKWebKit) - `setCurrentNode`, `parentNode`, `firstChild`, `lastChild`, `previousSibling`, `nextSibling`, `previousNode`, and `nextNode` validate guest `TreeWalker`, `ExceptionOrNode`, `Node`, `ContainerNode`, `NodeFilter`, and vtable/callback pointers through `GuestCopyIn`, `GuestCopyOut`, `GuestArena::HostWrite`, and platform executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `/proc/self/maps`, and non-null function-table indices on Emscripten; unsupported hosts throw) before reading, mutating refcounts, or invoking callbacks, publishing `ExceptionOrNode` before committing `TreeWalker::current` and throwing `std::invalid_argument` on unreadable, unwritable, non-executable, or overflowing/underflowing guest state while preserving `errno`; console behavior for invalid pointers is unverified.
