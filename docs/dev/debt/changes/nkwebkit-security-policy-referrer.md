# libSceNKWebKit

## add Unknown function info

- [WebCore::SecurityPolicy::generateReferrerHeader](../../../core/libs/prx/libSceNKWebKit/src/SecurityPolicyReferrer.cpp) (libSceNKWebKit) - console ABI and behavior are unmeasured. Follows [SecurityPolicy.cpp:75-136](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/SecurityPolicy.cpp#L75-L136) and ReferrerPolicy.h at `80f77e94`. Compares origins using `SecurityOrigin::isSameSchemeHostPort` without `OriginAccessPatterns` / origin access allowlists because `SecurityOrigin::canRequest` is not yet implemented on `main`. Unreadable guest pointers or out-of-range enum values throw `std::invalid_argument`. Closes when: measured on console and wired to `SecurityOrigin::canRequest`.
