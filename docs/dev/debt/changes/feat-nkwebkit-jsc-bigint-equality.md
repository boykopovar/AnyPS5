# libSceNKWebKit

## remove | `_ZN3JSC8JSBigInt6equalsEPS0_S1_` | `B3mdrwFTe5E` |

## remove | `_ZN3JSC8JSBigInt13equalsToInt32Ei` | `b+h9maAAa7s` |

## add Functional

- [JSC::JSBigInt::equals and equalsToInt32](../../../core/libs/prx/libSceNKWebKit/src/JscBigInt.cpp) (libSceNKWebKit) - length at 8. [608](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/JavaScriptCore/runtime/JSBigInt.h#L235-L249) places sign at 12, inline digits at 16. equalsToInt32 is an extension. [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/runtime/JSBigInt.h#L577-L579) uses a pointer at 16 from SDK 3. [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/JSBigInt.h#L620-L623) and [616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/runtime/JSBigInt.h#L624-L627) move these to 16 and 24 for SDK 6+ or zero. Assumes raw pointers and 64-bit digits. Unreadable data or over 16,384 compared digits throw std::invalid_argument. Closes when verified on console.
