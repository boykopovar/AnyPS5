# libSceNKWebKit

## add Functional

- [Changing attributes](../../../core/libs/prx/libSceNKWebKit/src/AttributeChange.cpp) (libSceNKWebKit) - the 30 exports work for programs from 6.00 to 8.60 and without a version. For all others each call throws, the documents exist for 613.1.17 only. As in WebKit nothing has a lock: elements, attribute nodes and lists may be used on the main run loop only. On a loaded page a change after which [DocumentNeeds.cpp](../../../core/libs/prx/libSceNKWebKit/src/DocumentNeeds.cpp) would refuse the page throws before it is made. So does a form action that is not surely secure on an `https` page, and a source for a script where scripts are on. This is stricter than WebKit for an element outside of the tree and for a script that was started before.
- [Page colours and class text](../../../core/libs/prx/libSceNKWebKit/src/DocumentStateExports.cpp) (libSceNKWebKit) - `setBgColor`, `setFgColor`, `setAlinkColor`, `setVlinkColor`, `setLinkColorForBindings` and `DOMTokenList::setValue` are known from the 3.20 image only; they answer for 6.00 to 8.60, whose published source still exports them, so a 3.20 program gets a stop.
- [Effects of a changed attribute](../../../core/libs/prx/libSceNKWebKit/src/DomTree.cpp) (libSceNKWebKit) - id, name, class, link state, form owner, base address, viewport and content language follow a change. Open: the tab index, `dir=auto`, `nonce`, part names, the link colours that `Document` takes from `body`, listeners of `on...` attributes, mutation records and style. As in WebKit, removing an element with a `p:id` before its `id` from the page ends the process. A wheel handler that was removed still counts, so `wheelEventHandlerCount` keeps throwing. `http-equiv` is judged by the setting the page was loaded with. An `input` with a `value` whose type changed to one that keeps its own value (hidden to text) throws when the type is changed back: `WebCore::HTMLInputElement::updateType` would write the kept value to the attribute.
- [Controls in a disabled fieldset](../../../core/libs/prx/libSceNKWebKit/src/HtmlFormControls.cpp) (libSceNKWebKit) - `willValidate` looks at the fieldsets around the control at each call. WebKit keeps the answer in the control and does not renew it when a disabled `<fieldset>` inside another disabled one loses its `disabled`: a control in its first `<legend>` still answers true there, and false here.

## remove `_ZN7WebCore11HTMLElement12setDraggableEb`

## remove `_ZN7WebCore11HTMLElement12setTranslateEb`

## remove `_ZN7WebCore11HTMLElement13setSpellcheckEb`

## remove `_ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE`

## remove `_ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE`

## remove `_ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE`

## remove `_ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE`

## remove `_ZN7WebCore12NamedNodeMap17removeNamedItemNSERKN3WTF10AtomStringES4_`

## remove `_ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE`

## remove `_ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_`

## remove `_ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE`

## remove `_ZN7WebCore7Element14setAttributeNSERKN3WTF10AtomStringES4_S4_`

## remove `_ZN7WebCore7Element15removeAttributeERKN3WTF10AtomStringE`

## remove `_ZN7WebCore7Element16setAttributeNodeERNS_4AttrE`

## remove `_ZN7WebCore7Element17removeAttributeNSERKN3WTF10AtomStringES4_`

## remove `_ZN7WebCore7Element18setAttributeNodeNSERNS_4AttrE`

## remove `_ZN7WebCore7Element19removeAttributeNodeERNS_4AttrE`

## remove `_ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb`

## remove `_ZN7WebCore7Element20setIntegralAttributeERKNS_13QualifiedNameEi`

## remove `_ZN7WebCore7Element22setTabIndexForBindingsEi`

## remove `_ZN7WebCore7Element28setUnsignedIntegralAttributeERKNS_13QualifiedNameEj`

## remove `_ZN7WebCore7Element34setAttributeWithoutSynchronizationERKNS_13QualifiedNameERKN3WTF10AtomStringE`

## remove `_ZN7WebCore7Element9setPseudoERKN3WTF10AtomStringE`

## remove `_ZN7WebCore8Document6setDirERKN3WTF10AtomStringE`
