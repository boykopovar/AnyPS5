# libSceNKWebKit

## add Unknown function info

- [Legacy user content URL patterns](../../../core/libs/prx/libSceNKWebKit/src/UserContentURLPattern.cpp) follow the [WebCore parser and matcher](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/UserContentURLPattern.cpp#L64-L229) and assume a 40-byte LP64 [pattern](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/UserContentURLPattern.h#L35-L67). Parsing requires a constructed receiver whose strings own valid references. Storage checks cannot verify allocation provenance. The later [StringView parser](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/UserContentURLPattern.h#L47-L99) has different symbols and layout. Closes when: PS5 measurements confirm legacy layout, partial updates on failed parses, matching and invalid storage behavior.
