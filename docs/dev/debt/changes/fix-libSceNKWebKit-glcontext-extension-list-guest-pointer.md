# libSceNKWebKit

## add Functional

- [GLContext extension lookup guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/GLContextExtensions.cpp) (libSceNKWebKit) - `WebCore::GLContext::isExtensionSupported` copies both the `extension` and the `extensionList` guest strings through `CopyGuestString_nid_no_patch` (65536-byte limit) and throws `std::invalid_argument` for an unreadable or unterminated string; the console's behaviour for invalid guest pointers is unmeasured. Closes when: console behaviour for invalid guest pointers in `GLContext::isExtensionSupported` is verified on hardware.
