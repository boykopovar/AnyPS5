# libSceJsc

## add Functional

- [Handle set write barrier](../../../core/libs/prx/libSceJsc/src/HandleSet.cpp) (libSceJsc) - not compared with a console module. It follows pinned [HandleSet.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/JavaScriptCore/heap/HandleSet.cpp#L70-L89) and [HandleSet.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/JavaScriptCore/heap/HandleSet.h#L43-L102): a handle slot is the 8-byte `JSValue` at offset 0 of a 24-byte node with `prev` at 8 and `next` at 16, the strong list starts at offset 24 of `HandleSet`, and cells use the `NotCellMask` 0xfffe000000000002. The immediate list is at 72 with two sentinels per list, at 48 with one ([613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/HandleSet.h#L62-L100)); the word at 64 is null only with two. A null argument or a node outside a list throws. Closes when: compared with a console module.

## remove | `_ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_` | `oSOlHR1+AKw` |
