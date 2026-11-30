# libSceNKWebKit

## add Functional

- [WebCore::StyleColor::isSystemColor](../../../core/libs/prx/libSceNKWebKit/src/WebCoreStyleColor.cpp) (libSceNKWebKit) - the CSS value IDs are unverified on console. The predicate follows [StyleColor.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/StyleColor.cpp#L55-L58). The four IDs agree in both reference revisions, c55364d53f97 and 73a35b43be7a, when preprocessing [CSSValueKeywords.in](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/CSSValueKeywords.in) for PlayStation and numbering from 1 as makevalues.pl does. Closes when: compared with a console module.
