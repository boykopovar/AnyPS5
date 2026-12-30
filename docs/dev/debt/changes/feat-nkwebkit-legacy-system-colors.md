# libSceNKWebKit

## add Older callable exports

- [WebCore::StyleColor::isSystemColor](../../../core/libs/prx/libSceNKWebKit/src/StyleColor.cpp) (NID `6OD-q4DoVyE`) - SDK selection, the 32-bit argument, generated IDs and 608 export visibility remain unverified on console. The [608 list](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/css/CSSValueKeywords.in#L31-L473) gives 17, 111–142 and 299 for positive SDKs below 3. The [610 list](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/css/CSSValueKeywords.in#L31-L479) gives 17, 111–149 and 305 otherwise. Later WebKit uses isSystemColorKeyword. Closes when: console checks verify the legacy export and SDK boundaries.
