# libSceNKWebKit

## change [WebCore::ProtectionSpaceBase predicates]

- [WebCore::ProtectionSpaceBase predicates](../../../core/libs/prx/libSceNKWebKit/src/WebCoreProtectionSpaceBase.cpp) have no console ABI or behavior verification. The 24-byte layout and enum values follow the [PS5 11.x WebKit source](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ProtectionSpaceBase.h). Closes when: compared with a console module.
