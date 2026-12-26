# libSceLibreSsl3

## add Functional

- [ENGINE_by_id](../../../core/libs/prx/libSceLibreSsl3/src/Engine.cpp) (libSceLibreSsl3) - not checked on a console. It follows the ENGINE stubs of LibreSSL 4.0.0 [`engine_stubs.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/engine/engine_stubs.c#L68-L73): every id gives null and the error queue is left as it is. 3.7.3 still had the ENGINE list and queued `ENGINE_R_NO_SUCH_ENGINE`, as libSceLibreSsl does. Closes when: compared with the console.
