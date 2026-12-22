# libSceLibreSsl3

## add Functional

- [SSL_SESSION_free](../../../core/libs/prx/libSceLibreSsl3/src/SslSessionDer.cpp) (libSceLibreSsl3) - follows the [LibreSSL 4.0.0 ssl_sess.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_sess.c) reference count and the 4.0 session layout, neither measured on a console. The last reference releases the peer certificate reference, the hostname and ticket buffers and the session; earlier references only decrement. An unreadable or unwritable session throws `GuestFault` instead of taking the console fault. A 2.5.4 session must not be passed.
