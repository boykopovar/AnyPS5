# libSceNKWebKit

## add Functional

- [Inspector::ContentSearchUtilities::findStylesheetSourceMapURL](../../../core/libs/prx/libSceNKWebKit/src/InspectorContentSearchRegex.cpp) (libSceNKWebKit) - follows [ContentSearchUtilities.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/ContentSearchUtilities.cpp#L178-L205). The JSC wrapper exposes the full match. Removing its fixed delimiters and adjacent spaces and tabs recovers the first capture, which excludes whitespace. The libregexp backend may differ from Yarr on resource limits. Null references and missing data for nonempty strings throw std::invalid_argument. Unreadable strings stop by name. Closes when the returned String ABI and match results are verified on console.

## remove | `_ZN9Inspector22ContentSearchUtilities26findStylesheetSourceMapURLERKN3WTF6StringE` | `VwaGH4DPYxg` |
