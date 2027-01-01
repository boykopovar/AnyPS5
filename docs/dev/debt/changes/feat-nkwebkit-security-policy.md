# libSceNKWebKit

## add Functional

- [WebCore::SecurityPolicy::generateReferrerHeader](../../../core/libs/prx/libSceNKWebKit/src/SecurityPolicy.cpp) (libSceNKWebKit) - not compared with a console module. This 3.20 export follows WebKit's `SecurityPolicy::generateReferrerHeader`, reusing `ProtocolPrefix`, `shouldHideReferrer`, `SecurityPolicyReferrerToOriginString`, `SecurityOrigin::createFromString`, and `SecurityOrigin::canRequest`; unknown `ReferrerPolicy` values above `8` stop via `NotImplementedAt_nid_no_patch`. `SecurityPolicy::allowAccessTo(const UserContentURLPattern&)` stays a stub because `WebCore::UserContentURLPattern` has no modeled guest ABI (`parse` and `matches` are stubs). Closes when: compared with a console module.
