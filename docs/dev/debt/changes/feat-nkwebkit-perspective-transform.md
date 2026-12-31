# libSceNKWebKit

## add Functional

- [WebCore::PerspectiveTransformOperation::dump](../../../core/libs/prx/libSceNKWebKit/src/PerspectiveTransformOperation.cpp) (libSceNKWebKit) - not compared with a console module: formats `perspective(<length>)` via `NKWebKit::Lengths::DumpLength` after converting `LegacyLength` and checking writable `TextStream` guest bytes; `Calculated` calls `NotImplemented_nid_no_patch`. `blend` still throws because the matrix-blend and `m34` extraction edge cases are unverified against the pinned source. Closes when: compared with a console module.
