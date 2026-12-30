# libSceNKWebKit

## remove | `_ZNK14OpaqueJSString6stringEv` | `7Xdw2-E1v4c` |

## add Functional

- [OpaqueJSString::string](../../../core/libs/prx/libSceNKWebKit/src/OpaqueJSString.cpp) (libSceNKWebKit) - The [11.x source](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/API/OpaqueJSString.cpp) returns an isolated WTF string. The HLE shares the libSceJsc `GuestJSString` handle. Its UTF-16 buffer includes a trailing zero and retains the source width for `tryCreate` and [ASCII UTF-8 input](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/JavaScriptCore/API/JSStringRef.cpp). The returned string owns its storage independently of the handle. A null or unreadable receiver or unreadable nonempty character buffer raises a guest fault. The JS context and WKString bridges construct UTF-16 inputs and may lose an earlier encoding choice. Foreign console object layouts are unverified. Closes when: compared on a console for each supported SDK.
