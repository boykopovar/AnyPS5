# libSceNKWebKit

## add Functional

- [JSC::BytecodeCacheError::operator=(const ParserError&) and message()](../../../core/libs/prx/libSceNKWebKit/src/JscBytecodeCacheError.cpp) (libSceNKWebKit) - unverified against a console module. Follows [PS5-WebKit-11.x BytecodeCacheError.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/runtime/BytecodeCacheError.cpp) and [WebKit 613](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/runtime/BytecodeCacheError.cpp) (identical `ParserError` and `WriteError` formatting across `c55364d5`, `b71d8cc4`, and `73a35b43`). `StandardError::message()` uses `StrerrorText_nid_no_patch` with `error_code=0x%08x` fallback matching `libc/src/Errors.cpp`; valueless `message()`, invalid indices, or null pointers throw `std::invalid_argument`, and invalid guest memory calls `NotImplementedAt_nid_no_patch`. Closes when: compared with a console module.

## remove | `_ZN3JSC18BytecodeCacheErroraSERKNS_11ParserErrorE` | `M9T9g4aScws` |

## remove | `_ZNK3JSC18BytecodeCacheError7messageEv` | `tzLyXXPWt64` |
