# libSceLibreSsl

## change [SSL_read, SSL_peek, SSL_write and SSL_shutdown unmodelled cases]

- [SSL_read, SSL_peek, SSL_write and SSL_shutdown unmodelled cases](../../../core/libs/prx/libSceLibreSsl/src/SslIo.cpp) (libSceLibreSsl) - a peer fatal alert, any other engine failure and a call after a failed handshake throw, where [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) queues the alert reason. `s3->alert_dispatch` stays 0, the engine holding unsent alerts. The engine reads and writes the guest socket itself, not through the `BIO` callbacks. Nothing is checked on the console.
