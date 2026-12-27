# libSceHttp

## change [Shared host HTTP client]

- [Shared host HTTP client](../../../core/libs/prx/libSceHttp/src/Client.cpp) - URL user information, non-ASCII URLs, encoded representations and non-chunked transfer codings remain unsupported and throw. Host DNS is blocking and cannot be cancelled; opening has no deadline and consumes its initial response to determine size. Every 200 or 203 response is buffered in full, with memory use growing with source size. A 206 containing only part of the representation needs a strong ETag, or no ETag and a valid HTTP-date Last-Modified at least 60 seconds before Date; otherwise an unconditional complete 200 or 203 is required before opening, and opening fails without it. Later redirects fail because validators are scoped to one resource. Console timeout and network-error mapping remain unverified. This host helper lacks proxy, cookie, authentication and Sony HTTP-context integration.

## add Functional

- [Shared host HTTP client TLS](../../../core/libs/prx/libSceHttp/src/ClientTls.cpp) - the console's trust roots, protocol versions, redirect policy and TLS error results for media sources are not measured. The host offers TLS 1.2 only, trusts the list served as `/<sandbox word>/common/cert/CA_LIST.cer` ([sandbox CA list](libkernel.md)) and throws naming that path when it holds no certificate. Any other TLS failure fails the open or read without a reason for the guest. Certificate revocation is not checked and client certificates are not supported. A redirect from HTTPS to HTTP is refused. A body whose end is marked only by the connection closing is refused without `close_notify`. IPv6 zone identifiers are refused, and shortened or decimal IPv4 hosts are checked as names, so they fail. For a name host, a certificate without alternative names is matched by its common name. Every range request makes a new connection with a full handshake, as sessions are not resumed. Closes when: measured on a PS5

# libSceAvPlayer

## change [HTTP file sources]

- [HTTP file sources](../../../core/libs/prx/libSceAvPlayer/src/HttpStream.cpp) remain unverified on PS5, and HLS remains unimplemented. Remote MP4/WebM inputs follow [SharpProspero's source types](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/Media/AvPlayer.cs#L187-L205); host HTTP byte ranges and redirects follow [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html#name-range), framing [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html#name-chunked-transfer-coding). Unsupported URL forms, encodings, proxy, cookie, authentication and console HTTP-context integration remain gaps in the [shared libSceHttp host client](libSceHttp.md#functional).
