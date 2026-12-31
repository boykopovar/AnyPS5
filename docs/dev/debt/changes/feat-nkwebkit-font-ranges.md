# libSceNKWebKit

## add Unknown function info

- [FontRanges::fontForFirstRange](../../../core/libs/prx/libSceNKWebKit/src/FontRanges.cpp) (libSceNKWebKit, `J4q5kQaotFE`) - unverified on console; matches the `FontRanges`, `Range`, `Ref<FontAccessor>`, and `FontAccessor` vtable slot 2 layout in WebKit [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/FontRanges.cpp), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/FontRanges.cpp), and [PS5-WebKit-11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/FontRanges.cpp). Null pointers, empty ranges, and null `Font` throw. `glyphDataForCharacter` and `fontForCharacter` remain throwing (`GlyphData`/`Font` diverge; no `Font::glyphDataForCharacter`). Closes when: verified on console.

## remove | `_ZNK7WebCore10FontRanges17fontForFirstRangeEv` | `J4q5kQaotFE` |
