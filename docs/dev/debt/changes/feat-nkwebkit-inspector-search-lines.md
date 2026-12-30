# libSceNKWebKit

## add Functional

- [Inspector::ContentSearchUtilities::searchInTextByLines](../../../core/libs/prx/libSceNKWebKit/src/InspectorContentSearchRegex.cpp) (libSceNKWebKit) - follows [ContentSearchUtilities.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/ContentSearchUtilities.cpp#L78-L176) and [SearchMatch](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/protocol/GenericTypes.json#L6-L12). Nonempty input includes a final empty line because lineEndings appends the text length twice. The libregexp matcher can differ from Yarr. Null pointers or missing character data for a nonempty string throw std::invalid_argument. Unreadable strings stop by name. Closes when the returned JSON array ABI and match results are verified on console.

## remove | `_ZN9Inspector22ContentSearchUtilities19searchInTextByLinesERKN3WTF6StringES4_bb` | `f3NfGChYjEs` |
