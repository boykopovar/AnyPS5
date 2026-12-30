# libSceJsc

## add Functional

- [Inspector::ScriptCallStack vector constructors, create and append](../../../core/libs/prx/libSceJsc/src/InspectorScriptCallStack.cpp) (libSceJsc) - [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptCallStack.cpp#L42-L87) transfers the vector and copies an appended frame. The factory assumes a hidden one-pointer Ref result. SDK 9.00 onward has a [different overload](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/ScriptCallStack.h#L48-L76). The old symbols default to untruncated with no parent. Buffers must be live libSceNKWebKit fastMalloc arrays. The factory and growth throw runtime_error without that provider and bad_alloc on a null allocation. Misaligned or overlapping transfer storage, inaccessible capacity or invalid string counts throw. Closes when the ABI and ownership transfers are verified on console.

## remove | `_ZN9Inspector15ScriptCallStack6createERN3WTF6VectorINS_15ScriptCallFrameELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE` | `oRiKVtbDDgo` |

## remove | `_ZN9Inspector15ScriptCallStackC1ERN3WTF6VectorINS_15ScriptCallFrameELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE` | `kWQbgfGBRqQ` |
