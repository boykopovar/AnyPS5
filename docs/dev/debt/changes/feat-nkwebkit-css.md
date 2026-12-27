# libSceNKWebKit

## add Functional

- [Keyword numbers](../../../core/libs/prx/libSceNKWebKit/src/CssKeywords.cpp) (libSceNKWebKit) - the numbers of `cssValueKeywordID` are unverified on a console. They follow the lists of [610.2.8](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/css/CSSValueKeywords.in) from 3.00 to 5.50, [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/css/CSSValueKeywords.in) from 6.00 to 8.60 and [616.1.27](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/css/CSSValueKeywords.in) from 9.00 on, with the build options that Sony published. From 9.00 on `CSS_PAINTING_API` and `APPLICATION_MANIFEST` follow `ENABLE_EXPERIMENTAL_FEATURES`, which is off by default; a console built with it has other numbers. Programs below 3.00, whose WebKit has an older list, get a throw. Closes when: compared with console modules.
- [Selector parser](../../../core/libs/prx/libSceNKWebKit/src/CssSelectorParser.cpp) (libSceNKWebKit) - a selector with more than 256 levels of parentheses throws. WebKit 613.1.17 built for a PC still reads 3,000 levels. Closes when: such a selector is read.

## remove `_ZN7WebCore17cssValueKeywordIDEN3WTF10StringViewE`
