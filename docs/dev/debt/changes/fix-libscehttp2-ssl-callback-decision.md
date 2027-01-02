# libSceHttp2

## change [libSceHttp2 SSL callbacks]

- [libSceHttp2 SSL callbacks](../../../core/libs/prx/libSceHttp2/Transport.cpp) - callback scheduling and refusal error mappings remain unverified on a console. A callback answer equal to a polling code (`0x8095f013`, `0x8095f014`) is polled here, so the callback is asked again on the next poll; the console's handling of that value is not measured. The SSL-context/error-mask/certificate-chain/user-argument signature follows the [on-device header](https://github.com/etaHEN/etaHEN/blob/03d016fd316ecf0a1841465bef8937a71352bff0/Source%20Code/include/libhttp2.h#L22-L27). libSceSsl supplies real peer handles and verification flags for each TLS hop. Refusal and unsupported verification failures throw while their native HTTP2 error mappings are unknown. Changing active-request options remains unsupported.
