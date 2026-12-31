# libSceNKWebKit

## add Functional

- [Keyword numbers](../../../core/libs/prx/libSceNKWebKit/src/CssKeywords.cpp) (libSceNKWebKit) - the numbers of `cssValueKeywordID` are unverified on a console. They follow the lists of [610.2.8](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/css/CSSValueKeywords.in) from 3.00 to 5.50, [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/css/CSSValueKeywords.in) from 6.00 to 8.60 and [616.1.27](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/css/CSSValueKeywords.in) from 9.00 on, with the build options that Sony published. From 9.00 on `CSS_PAINTING_API` and `APPLICATION_MANIFEST` follow `ENABLE_EXPERIMENTAL_FEATURES`, which is off by default; a console built with it has other numbers. Programs below 3.00, whose WebKit has an older list, get a throw. Closes when: compared with console modules.
- [Selector parser](../../../core/libs/prx/libSceNKWebKit/src/CssSelectorParser.cpp) (libSceNKWebKit) - a selector with more than 256 levels of parentheses throws. WebKit 613.1.17 built for a PC still reads 3,000 levels. Closes when: such a selector is read.
- [Selector queries](../../../core/libs/prx/libSceNKWebKit/src/SelectorQueryExports.cpp) (libSceNKWebKit) - `querySelector`, `querySelectorAll`, `matches` and `closest` throw for programs below 6.00 and from 9.00 on: a program gets its first document from `allDocuments`, which serves 6.00 to 8.60 only. On a console the documents of loaded pages are in the web process, so a program finds none of them there. The destructors of the list that `querySelectorAll` returns throw when it has a JavaScript wrapper; nothing makes one here yet. Closes when: documents of the other versions have their own layout, `allDocuments` lists them, and a wrapper can be freed.
- [Selector matching](../../../core/libs/prx/libSceNKWebKit/src/CssSelectorMatcher.cpp) (libSceNKWebKit) - these throw while a query is answered: `:focus`, `:focus-within` and `:focus-visible` when an element has the focus, and in a loaded page with `autofocus` or a fragment in its address; `:target` in a loaded page with a fragment; `:window-inactive` in a loaded page; `:playing` and the other media states of `<audio>` and `<video>`; `:lang()` with a range that starts with a hyphen; more than 1,000 nested matches; `:has()` and `:focus-visible` after `WKPreferencesSetExperimentalFeatureForKey` has switched either off. States that need drawing, a pointer or a running script (`:hover`, `:active`, `:fullscreen`, `:autofill`) are always false. Closes when: focus, fragments and media elements exist.
- [Form states in selectors](../../../core/libs/prx/libSceNKWebKit/src/ElementStates.cpp) (libSceNKWebKit) - these throw in a query: `:checked` for an `<option>` in a `<select>` and for a radio button whose group has two ticked ones; states of a radio group with a `form` attribute, `:default` of a button beside others with one; in a tree with an element at the top, `:valid`, `:invalid`, `:in-range`, `:out-of-range` and what a form, fieldset, radio group or `<select>` decides; `:valid` and `:invalid` for a required `<select>`, `pattern`, a range with `step`, an email or URL value, and a `<fieldset>` outside a document; every state that reads a number value, and `:in-range` and `:out-of-range` for a number with limits. States come from the attributes, as no finished export changes a control after parsing. States of radio buttons, `:default` and `:valid` of forms walk the whole document for each element (4,000 radio buttons: 2.5 s). Closes when: controls keep their own values and groups.

## remove `_ZN7WebCore17cssValueKeywordIDEN3WTF10StringViewE`

## remove `_ZN7WebCore13ContainerNode13querySelectorERKN3WTF6StringE`

## remove `_ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE`

## remove `_ZN7WebCore14StaticNodeListD0Ev`

## remove `_ZN7WebCore14StaticNodeListD1Ev`

## remove `_ZN7WebCore7Element7closestERKN3WTF6StringE`

## remove `_ZN7WebCore7Element7matchesERKN3WTF6StringE`

## remove `_ZNK7WebCore14StaticNodeList4itemEj`
