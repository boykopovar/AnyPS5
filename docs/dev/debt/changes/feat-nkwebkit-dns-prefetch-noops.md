# libSceNKWebKit

## add Functional

- [WebCore::resolveDNS, prefetchDNS and stopResolveDNS](../../../core/libs/prx/libSceNKWebKit/src/DNS.cpp) (libSceNKWebKit) - not compared with a console module. In the source that Sony [publishes](https://www.playstation.com/en-us/oss/ps5/webkit/) for 3.00, 8.00 and 11.00, `DNSResolveQueuePlayStation.cpp` leaves `resolve` and `stopResolve` as `notImplemented()`: a program that calls `resolveDNS` with a name never gets an answer, and it gets none here. Only from 9.00 on, and only for an empty name, [DNS.cpp](https://github.com/WebKit/WebKit/blob/webkitgtk-2.42.0/Source/WebCore/platform/network/DNS.cpp) calls back with `CannotResolve`, before it returns. `prefetchDNS` hands the name to a closed library there and reports nothing back; here it does nothing. Closes when: compared with a console module.

## remove `_ZN7WebCore11prefetchDNSERKN3WTF6StringE`

## remove `_ZN7WebCore14stopResolveDNSEm`

## remove `_ZN7WebCore10resolveDNSERKN3WTF6StringEmONS0_17CompletionHandlerIFvONSt12experimental15fundamentals_v38expectedINS0_6VectorINS_9IPAddressELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEENS_8DNSErrorEEEEEE`
