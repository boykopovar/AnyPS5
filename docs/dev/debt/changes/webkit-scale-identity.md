# libSceNKWebKit

## add Unknown function info

- [ScaleTransformOperation::isIdentity](../../../core/libs/prx/libSceNKWebKit/src/ScaleTransformIdentity.cpp) - console execution and object layout remain unmeasured. Follows the pinned [ScaleTransformOperation.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/ScaleTransformOperation.h), with doubles at offsets 16, 24 and 32 after the existing 16-byte transform base. Only accessed factors are copied through checked guest reads; null, inaccessible and overflowing factor addresses raise `GuestFaultError`. Closes when: compared with the console.
