# libSceNKWebKit

## add Functional

- [`WebCore::BidiContext` result guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/BidiContext.cpp) (libSceNKWebKit) - the console's behaviour for an unwritable guest `BidiContextRef` result in `BidiContext::create` and `BidiContext::copyStackRemovingUnicodeEmbeddingContexts` is unmeasured; both exports check the result object under `GuestArena::HostWrite` and `GuestWritable_nid_no_patch` before writing `ptr`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in these exports is verified on hardware.
