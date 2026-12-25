# libSceLibreSsl

## add Functional

- [SSL_get1_session, SSL_get_peer_certificate](../../../core/libs/prx/libSceLibreSsl/src/SslSession.cpp) - both take a reference on what they return: `SSL_get1_session` returns the connection's session with its count raised, and `SSL_get_peer_certificate` returns the session's peer certificate with its count raised, or null when the connection or session has neither. `SSL_get_peer_cert_chain` stays unimplemented because the session's certificate chain is not modelled. Console behaviour and the Windows output are unverified. Closes when: compared with the console.
