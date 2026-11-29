# libSceNKWebKit

## add Unknown function info

- [WebCore::CSSParser::parseColor](../../../core/libs/prx/libSceNKWebKit/src/CSSParserColor.cpp) (libSceNKWebKit) - console ABI and behavior are unmeasured. Follows [CSSParser.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/css/parser/CSSParser.cpp#L102-L108), CSSParserFastPaths, CSSPropertyParserHelpers, ColorData.gperf and ColorConversion at `80f77e94`. Returns inline sRGBA via hidden sret `WebCore::Color*`; modern CSS Color 4 functions (`hwb()`, `lab()`, `lch()`, `oklab()`, `oklch()`, `color()`, `color-mix()`, relative colors, `none`) and system/`currentColor` keywords return `Color{0}`. Unreadable guest pointers throw `std::invalid_argument`. Closes when: measured on console.
