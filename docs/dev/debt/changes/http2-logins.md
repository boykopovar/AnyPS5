# libSceHttp2

## change [libSceHttp2 authentication responses]

- [libSceHttp2 authentication responses](../../../core/libs/prx/libSceHttp2/Transport.cpp) - no login exchange is measured on a PS5. The callback's arguments, 0 continuing and any other result becoming the request's error, and the limit of 6 attempts follow [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/Net/Http2.cs). With authentication enabled (the default) and a callback set, a 401 with Basic or Digest (MD5, SHA-256, their `-sess` forms; `qop` `auth` or none) uses a saved login or asks the callback, prefers Digest, and repeats the request; one with a body and a seventh refusal throw. Any other 401, and every 407, reaches the title. [RFC 7616](https://www.rfc-editor.org/rfc/rfc7616.html) and [RFC 7617](https://www.rfc-editor.org/rfc/rfc7617.html) give the header. Closes when: a PS5 payload records a Basic and a Digest login

## add Functional

- [libSceHttp2 saved credentials](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - when a login is saved and when it is reused are not measured. A login the callback marks to save is kept per context, origin and realm, answers later challenges without calling the callback, and is dropped once refused or by `sceHttp2AuthCacheFlush`. It is not sent before a challenge or after a redirect; an `Authorization` header the title adds itself is sent at once and kept on a same-origin redirect. Closes when: measured on a PS5
- [libSceHttp2 logins without TLS](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - whether a PS5 answers a challenge on an `http://` URL is not measured. A login is sent there as on `https://`, so a Basic password crosses the network unencrypted, also when an `https://` URL redirects to `http://` and the callback answers again. A login saved for an `https://` origin is never used for `http://`. Closes when: measured on a PS5
