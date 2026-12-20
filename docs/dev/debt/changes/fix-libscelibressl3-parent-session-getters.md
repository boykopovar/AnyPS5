# libSceLibreSsl3

## add Functional

- [SSL_get1_session and SSL_get_peer_certificate](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. The module's `SSL_new` forwards to libSceLibreSsl and returns that library's connection layout, so for a connection with a method other than this module's `TLS_method` both read the session at offset 128 of that layout. Without a session they return null, as `SSL_get_peer_certificate` does for a session without a peer certificate; otherwise they throw before taking a reference, because this module's `SSL_SESSION_up_ref` and `SSL_SESSION_free` assume the 3.x layout and libSceLibreSsl's `X509_free` throws. On the console this module's `SSL_new` builds a LibreSSL 3.x connection; that layout difference is not measured. Connections with this module's `TLS_method` or no method still return null without a session and throw with one. Closes when: compared with the console.
