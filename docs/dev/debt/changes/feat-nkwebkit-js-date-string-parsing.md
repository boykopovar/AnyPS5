# libSceNKWebKit

## add Functional

- [Date strings](../../../core/libs/prx/libSceNKWebKit/src/JscDate.cpp) (libSceNKWebKit) - console behavior unverified. `Date.parse`, `new Date(string)` and `JSObjectMakeDate` follow [`DateCache::parseDate`](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/runtime/JSDateMath.cpp): WTF's ES5 parser, then its legacy one. Local strings use the existing PlayStation `WTF::calculateLocalTimeOffset` adapter with its fixed-2019 host-offset approximation, falling back to QuickJS if offset lookup fails. Linux tests pin UTC values around DST transitions in New York and Rome. Replacing U+202F by a space follows the pinned source, possibly newer than the console module. Date formatting is still the engine's. Closes when: compared with a console.
