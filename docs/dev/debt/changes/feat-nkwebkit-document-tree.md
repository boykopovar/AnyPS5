# libSceNKWebKit

## add Unknown function info

- [Document layout](../../../core/libs/prx/libSceNKWebKit/src/DocumentAbi.hpp) (libSceNKWebKit) - partly compared with a console module. [WebKitLayouts.hpp](../../../core/libs/prx/libSceNKWebKit/src/WebKitLayouts.hpp) lists the offsets of WebKit 613.1.17 ([Document.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Document.h), [ScriptExecutionContext.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/ScriptExecutionContext.h)). The two that the module's own code gives, the frame at 0x188 ([FrameForwardExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/FrameForwardExports.cpp)) and `styleRecalcCount` at 0x898 ([DocumentStateExports.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp)), agree; the others are unverified.
- [Node, element and tree scope exports](../../../core/libs/prx/libSceNKWebKit/src/DomExports.cpp) (libSceNKWebKit) - unverified on a console. The object layouts in [NodeAbi.hpp](../../../core/libs/prx/libSceNKWebKit/src/NodeAbi.hpp) follow WebKit 613.1.17 ([Node.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Node.h), [Element.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Element.h), [ElementData.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/ElementData.h)); no console module was compared. `Node::compareDocumentPosition` orders disconnected nodes by address; upstream orders them by a hash of the address.

## add Functional

- [Document](../../../core/libs/prx/libSceNKWebKit/src/DomDocument.cpp) (libSceNKWebKit) - only documents without a frame are created. For the document of a loaded page the MIME type, the encoding, the settings of the origin and whether `http-equiv` counts are kept beside the members, so its `frame` and `decoder` stay empty too. The origin of a page with a `blob:` address needs the blob registry, so calls that read it throw. Only the document of a loaded page and its template document have settings, and only for a program from 6.00 to 8.60 or without a version. Members of later layers stay empty: quirks, content security policy, resource loader, style scope, style sheets, editor, selection, markers, font selector, event loop and undo manager. Timers are zero bytes and never start. The vtables of the secondary bases throw and name the class and slot. Documents and nodes are for the main thread only, as in WebKit, which asserts it and has no lock on `allDocumentsMap()`.
- [HTML parser](../../../core/libs/prx/libSceNKWebKit/src/HtmlTreeBuilder.cpp) (libSceNKWebKit) - fragment parsing (`innerHTML`), `document.write`, custom elements, `srcdoc` documents and telephone number links are not ported. A script that would run and a blank `src` on a script with `onerror` throw; scripts that never run, such as data blocks, are kept as plain elements. The rules follow WebKit 613.1.17 for every program, except that from 9.00 on, as in 616.1, `]]]>` ends a CDATA section and `</form>` closes no second form; the trees were compared with a build of 613.1.17, not with a console. From 9.00 on, WebKit 616.1 also no longer adds to a text node that has reached its limit.
- [Document tree](../../../core/libs/prx/libSceNKWebKit/src/DomTree.cpp) (libSceNKWebKit) - every element is a plain `Element` or `HTMLTemplateElement`; the state of the other element classes is absent. `input`, `audio` and `video` have the size of their class, and the bytes behind `Element` are zero. The vtable slots of nodes, elements and documents throw, except `nodeType`. Class names, inline style, presentational style, renderers, script wrappers and all rare data except attribute nodes, the attribute map and the class list are not built. Releasing or copying an element that has them throws, as does releasing a node with event listeners and moving an element with attribute nodes to another document. The tab index and style bits stay 0, no element is upgraded to a custom element and `TreeScope` has no observer registry.
- [Document tree exports by system version](../../../core/libs/prx/libSceNKWebKit/src/DomExportSupport.hpp) (libSceNKWebKit) - only programs of a system version from 6.00 up to, but not including, 9.00 or without a version can use them. Older and newer programs have WebKit 610 or 616, whose nodes, elements and documents have other layouts and virtual functions, so the exports that read or change the tree throw `NotImplemented_nid_no_patch` for them. `Document::styleRecalcCount` answers for every version, but only for a document without a page (see *Document layout*). Loading a page does not depend on this.
- [Id and name maps](../../../core/libs/prx/libSceNKWebKit/src/DomTree.cpp) (libSceNKWebKit) - the two maps of `TreeScope` are host containers behind the upstream members, so guest code that reads a `TreeScopeOrderedMap` itself misreads them.
- [Moving parsed nodes](../../../core/libs/prx/libSceNKWebKit/src/HtmlConstructionSite.cpp) (libSceNKWebKit) - a move that would put a node into itself or into one of its descendants is skipped; upstream has no check there.
- [Element attributes](../../../core/libs/prx/libSceNKWebKit/src/ElementAttributes.cpp) (libSceNKWebKit) - every export that reads attributes throws when the `style` attribute or an animated SVG attribute has to be synchronized first. [`shadowHost`](../../../core/libs/prx/libSceNKWebKit/src/DomExports.cpp) throws inside a shadow tree.

## remove `_ZN7WebCore13CharacterData13substringDataEjj`

## remove `_ZN7WebCore4Node14removedLastRefEv`

## remove `_ZN7WebCore4Node23compareDocumentPositionERS0_`

## remove `_ZN7WebCore8Document22createDocumentFragmentEv`

## remove `_ZN7WebCore8Document4headEv`

## remove `_ZNK7WebCore13ContainerNode15countChildNodesEv`

## remove `_ZNK7WebCore16DocumentFragment14getElementByIdERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore4Node10shadowHostEv`

## remove `_ZNK7WebCore4Node11isEqualNodeEPS0_`

## remove `_ZNK7WebCore4Node11textContentEb`

## remove `_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore4Node13ownerDocumentEv`

## remove `_ZNK7WebCore4Node14isDescendantOfERKS0_`

## remove `_ZNK7WebCore4Node16computeNodeIndexEv`

## remove `_ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_`

## remove `_ZNK7WebCore4Text9wholeTextEv`

## remove `_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE`

## remove `_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore7Element12hasAttributeERKNS_13QualifiedNameE`

## remove `_ZNK7WebCore7Element13hasAttributesEv`

## remove `_ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_`

## remove `_ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_`

## remove `_ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE`

## remove `_ZNK7WebCore7Element28getUnsignedIntegralAttributeERKNS_13QualifiedNameE`

## remove `_ZNK7WebCore8Document10compatModeEv`

## remove `_ZNK7WebCore8Document14bodyOrFramesetEv`

## remove `_ZNK7WebCore8Document4bodyEv`

## remove `_ZNK7WebCore8Document7doctypeEv`

## remove `_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE`

## remove `_ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE`

## remove `_ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE`
