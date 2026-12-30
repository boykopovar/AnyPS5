# libSceNKWebKit

## add Older callable exports

- [WebCore::SecurityOrigin::create from protocol, host and port](../../../core/libs/prx/libSceNKWebKit/src/SecurityOrigin.cpp) (libSceNKWebKit) - this 3.20 export follows [WebKit 610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/page/SecurityOrigin.cpp#L565-L572). The [WTF::Optional copy and move constructors](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/Optional.h#L414-L437) imply a caller-provided temporary passed by address, with the flag at byte zero and the port at byte two. This argument convention and the SDK selection are unverified on console. SDK zero and SDKs from 6.00 on throw. The URL parser and default-port lookup are shared with SecurityOriginData::securityOrigin.
