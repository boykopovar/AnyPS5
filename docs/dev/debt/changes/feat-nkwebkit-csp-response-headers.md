# libSceNKWebKit

## add Unknown function info

- [ContentSecurityPolicyResponseHeaders](../../../core/libs/prx/libSceNKWebKit/src/ContentSecurityPolicyResponseHeaders.cpp) (libSceNKWebKit) - follows the matching layout and constructor in WebKit [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/page/csp/ContentSecurityPolicyResponseHeaders.cpp), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyResponseHeaders.cpp), and [PS5-WebKit-11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/csp/ContentSecurityPolicyResponseHeaders.cpp), using the existing SDK-versioned `ResourceResponseBase::httpHeaderField` and `httpStatusCode` exports and `WTF::fastMalloc`. Closes when: layout and behavior are measured on console.
