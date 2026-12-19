# libSceNKWebKit

## add Functional

- [OpaqueJSString::tryCreate](../../../core/libs/prx/libSceNKWebKit/src/OpaqueJSString.cpp) (libSceNKWebKit) - not compared with a console module. Both overloads follow the pinned [OpaqueJSString.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/JavaScriptCore/API/OpaqueJSString.cpp#L35-L49): a null `WTF::String` gives a null `RefPtr`, any other string gives a new `OpaqueJSString` with one reference. The HLE `OpaqueJSString` is the `GuestJSString` that `JSStringRef` already uses; the result copies 8-bit or 16-bit characters and works with `JSStringRetain`/`JSStringRelease`. Overloads read the guest `WTF::String` impl and validate `StringImpl` and characters with `GuestReadable`/`GuestCopyIn`; the rvalue overload publishes the cleared source with `HostWrite`/`GuestWritable`/`GuestCopyOut` after creating the result; unreadable strings or an unwritable rvalue destination throw `std::invalid_argument`. Closes when: compared with a console module.

## remove `_ZN14OpaqueJSString9tryCreateEON3WTF6StringE`

## remove `_ZN14OpaqueJSString9tryCreateERKN3WTF6StringE`
