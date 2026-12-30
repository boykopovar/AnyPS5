# libSceNKWebKit

## remove | `_ZNK7WebCore4Node7baseURIEv` | `IoGwVQHItWY` |

## add Functional

- [Node::baseURI](../../../core/libs/prx/libSceNKWebKit/src/DomExports.cpp) (libSceNKWebKit) - [WebKit 613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Node.cpp#L1353-L1357) borrows the document’s base URL or the shared about:blank URL if its string is null. The lookup checks the live 613 document registry but cannot verify node provenance. Callers must keep the tree and its mappings live on the main thread. The borrowed member reflects later base URL changes. An unresolved content security policy on a base element stops the query. The return address and fault behavior are unverified on console.
