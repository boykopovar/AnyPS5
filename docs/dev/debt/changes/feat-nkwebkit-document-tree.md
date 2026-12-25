# libSceNKWebKit

## add Unknown function info

- [Document layout](../../../core/libs/prx/libSceNKWebKit/src/DocumentAbi.hpp) (libSceNKWebKit) - partly compared with a console module. [WebKitLayouts.hpp](../../../core/libs/prx/libSceNKWebKit/src/WebKitLayouts.hpp) lists the offsets of WebKit 613.1.17 ([Document.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Document.h), [ScriptExecutionContext.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/ScriptExecutionContext.h)). The two that the module's own code gives, the frame at 0x188 ([FrameForwardExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/FrameForwardExports.cpp)) and `styleRecalcCount` at 0x898 ([FieldGetters.cpp](../../../core/libs/prx/libSceNKWebKit/src/FieldGetters.cpp)), agree; the others are unverified.

## add Functional

- [Document](../../../core/libs/prx/libSceNKWebKit/src/DomDocument.cpp) (libSceNKWebKit) - only documents without a frame are created. Members of later layers stay empty: settings, quirks, content security policy, resource loader, style scope, style sheets, editor, selection, markers, font selector, event loop and undo manager. Timers are zero bytes and never start. The vtables of the secondary bases throw and name the class and slot.
- [Document tree](../../../core/libs/prx/libSceNKWebKit/src/DomTree.cpp) (libSceNKWebKit) - every element is a plain `Element` or `HTMLTemplateElement`; the state of the other element classes is absent. The vtable slots of nodes, elements and documents throw, except `nodeType`. Class names, inline style, presentational style, rare data, renderers and script wrappers are not built, and releasing or copying an element that has them throws, as does releasing a node with event listeners. The tab index, custom element and style bits stay 0 and `TreeScope` has no observer registry.
- [Id and name maps](../../../core/libs/prx/libSceNKWebKit/src/DomTree.cpp) (libSceNKWebKit) - the two maps of `TreeScope` are host containers behind the upstream members, so guest code that reads a `TreeScopeOrderedMap` itself misreads them.
