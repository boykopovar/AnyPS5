# libSceHttp2

## add Functional

- [sceHttp2CreateTemplate](../../../core/libs/prx/libSceHttp2/Export.cpp) - a null `user_agent` creates the template with an empty user agent instead of throwing. PPSA34056 passes null with `http_ver` 2 and auto-proxy 1; the firmware 13.40 native body stores the pointer without a null check, and the title continues on a console. The user agent sent on the wire for that call is unmeasured. Closes when: measured on a PS5.
