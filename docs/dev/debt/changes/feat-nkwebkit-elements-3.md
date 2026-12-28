# libSceNKWebKit

## add Unknown function info

- [Link address exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlDocumentElementExports.cpp) (libSceNKWebKit) - unverified on a console. `HTMLAnchorElement::href` and `origin` throw where `Document::completeURL` does. `origin` also throws for a `blob:` address, as `SecurityOrigin::create` does, and stays in the export table with it. They follow HTMLAnchorElement.cpp and HTMLBaseElement.cpp in [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html) and were compared with a build of that source.

## remove `_ZNK7WebCore17HTMLAnchorElement4hrefEv`

## remove `_ZN7WebCore17HTMLAnchorElement4textEv`

## remove `_ZNK7WebCore15HTMLBaseElement4hrefEv`
