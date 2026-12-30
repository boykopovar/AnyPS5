# libSceJsc

## add Functional

- [Inspector::AgentRegistry::append](../../../core/libs/prx/libSceJsc/src/InspectorAgentRegistry.cpp) (libSceJsc) - follows [append](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InspectorAgentRegistry.cpp#L38-L49) and [Vector.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/Vector.h#L1078-L1082). Assumes the caller passes a one-pointer unique_ptr by address and the registry begins with the 16-byte vector used by libSceNKWebKit. An empty owner moves too. Dispatch and destruction reject null entries. The by-value owner slot, vector header and backing storage must be aligned and disjoint. Existing buffers must use WTF fastMalloc. Growth requires the registered allocator from libSceNKWebKit. Invalid storage or capacity throws. Closes when the argument ABI and growth behavior are verified on console.

## remove | `_ZN9Inspector13AgentRegistry6appendESt10unique_ptrINS_18InspectorAgentBaseESt14default_deleteIS2_EE` | `73e3FnFmw6k` |
