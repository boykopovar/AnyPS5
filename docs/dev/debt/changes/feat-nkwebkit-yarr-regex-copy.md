# libSceNKWebKit

## add Functional

- [JSC::Yarr::RegularExpression copy constructors](../../../core/libs/prx/libSceNKWebKit/src/YarrRegularExpression.cpp) (libSceNKWebKit) - unverified against a console module. `C1`/`C2` copy `d` and increment its 32-bit `refCount` at offset 0 ([610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/yarr/RegularExpression.cpp#L90-L93), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/yarr/RegularExpression.cpp#L90-L93), [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/yarr/RegularExpression.cpp#L80-L83)). Null/invalid/unowned inputs, `refCount` overflow, or unwritable `this` throw `std::invalid_argument` (preserving `errno`, restoring `refCount` on write failure); `this` is never read or released. Closes when: compared with a console module.

## remove | `_ZN3JSC4Yarr17RegularExpressionC1ERKS1_` | `MEted8DT97Y` |

## remove | `_ZN3JSC4Yarr17RegularExpressionC2ERKS1_` | `W0owwPgCHfg` |
