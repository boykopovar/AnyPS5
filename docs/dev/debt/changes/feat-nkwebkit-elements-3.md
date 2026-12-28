# libSceNKWebKit

## add Unknown function info

- [Link, script and title element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlDocumentElementExports.cpp) (libSceNKWebKit) - unverified on a console. `HTMLAnchorElement::href` and `origin` throw where `Document::completeURL` does. `origin` also throws for a `blob:` address, as `SecurityOrigin::create` does, and stays in the export table with it. `href`, `origin` and the address of a base follow the URL parser on `main`, which differs from 613 for some hosts: `http://bücher-.example/` is valid there and invalid here, `http://1.2.3.4.5/` the other way round. They follow the files of the five classes in [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html) and were compared with a build of that source.

## remove `_ZNK7WebCore17HTMLAnchorElement4hrefEv`

## remove `_ZN7WebCore17HTMLAnchorElement4textEv`

## remove `_ZNK7WebCore15HTMLBaseElement4hrefEv`

## remove `_ZNK7WebCore15HTMLLinkElement3relEv`

## remove `_ZNK7WebCore15HTMLLinkElement11crossOriginEv`

## remove `_ZNK7WebCore17HTMLScriptElement11crossOriginEv`

## remove `_ZNK7WebCore16HTMLTitleElement4textEv`
