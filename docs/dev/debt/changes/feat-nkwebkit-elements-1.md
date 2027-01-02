# libSceNKWebKit

## add Unknown function info

- [Attribute node, attribute map and class list exports](../../../core/libs/prx/libSceNKWebKit/src/ElementAttributeExports.cpp) (libSceNKWebKit) - unverified on a console. The layouts in [HtmlElementAbi.hpp](../../../core/libs/prx/libSceNKWebKit/src/HtmlElementAbi.hpp) follow WebKit 613.1.17 ([Attr.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Attr.h), [NamedNodeMap.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/NamedNodeMap.h), [DOMTokenList.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/DOMTokenList.h), [ElementRareData.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/ElementRareData.h)); no console module was compared. The answers were compared with a build of that source.

## add Functional

- [Attribute nodes](../../../core/libs/prx/libSceNKWebKit/src/ElementRareData.cpp) (libSceNKWebKit) - the list of an element's attribute nodes is kept behind its rare data; upstream keeps it in a map of the process that no export returns. `Attr::style` is always empty.
- [Element::computeInheritedLanguage](../../../core/libs/prx/libSceNKWebKit/src/ElementAttributeExports.cpp) (libSceNKWebKit) - known from the 3.20 image only; it answers for 6.00 to 8.60, whose published source still exports it, so a 3.20 program gets a stop.

## remove `_ZN7WebCore12DOMTokenList6tokensEv`

## remove `_ZN7WebCore12NamedNodeMap3refEv`

## remove `_ZN7WebCore12NamedNodeMap5derefEv`

## remove `_ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE`

## remove `_ZN7WebCore7Element18getAttributeNodeNSERKN3WTF10AtomStringES4_`

## remove `_ZN7WebCore7Element9classListEv`

## remove `_ZNK7WebCore12DOMTokenList5valueEv`

## remove `_ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_`

## remove `_ZNK7WebCore12NamedNodeMap4itemEj`

## remove `_ZNK7WebCore12NamedNodeMap6lengthEv`

## remove `_ZNK7WebCore4Attr5valueEv`

## remove `_ZNK7WebCore7Element10attributesEv`

## remove `_ZNK7WebCore7Element15absoluteLinkURLEv`

## remove `_ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE`
