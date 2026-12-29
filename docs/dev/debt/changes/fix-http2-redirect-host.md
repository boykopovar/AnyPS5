# libSceHttp2

## change [Host request header]

- [Host request header](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - a `Host` header set with `sceHttp2AddRequestHeader` becomes the request's `:authority` pseudo-header and is not sent as a `Host` field, following the HTTP/1.1-to-HTTP/2 translation in [RFC 9113 section 8.3.1](https://www.rfc-editor.org/rfc/rfc9113.html#section-8.3.1). The last value set wins. A redirect to another origin drops it, so the new origin receives its own authority ([RFC 9112 section 3.2](https://www.rfc-editor.org/rfc/rfc9112.html#section-3.2)); a redirect within the origin keeps it. The console's handling of a `Host` that differs from the URL authority and of whitespace in the value, and what it sends after a redirect, are not measured; here whitespace throws.
