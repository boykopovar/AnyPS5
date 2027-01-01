# libSceNKWebKit

## add Functional

- [GLContext extension lookup guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/GLContextExtensions.cpp) (libSceNKWebKit) - `WebCore::GLContext::isExtensionSupported` copies the `extension` string with `CopyGuestString_nid_no_patch` (65536-byte limit) and scans the `extensionList` guest string in 4096-byte-aligned chunks with an overlap instead of copying the whole list; an unreadable string throws `std::invalid_argument`; the console's behaviour for invalid guest pointers is unmeasured. Closes when: console behaviour for invalid guest pointers in `GLContext::isExtensionSupported` is verified on hardware.
