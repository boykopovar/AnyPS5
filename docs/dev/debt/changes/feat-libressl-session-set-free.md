# libSceLibreSsl

## remove [SSL_SESSION_free]

## add Functional

- [SSL_set_session and SSL_SESSION_free](../../../core/libs/prx/libSceLibreSsl/src/SslSession.cpp) (libSceLibreSsl) - nothing is checked on the console. The session model now spells out the 232-byte LibreSSL 2.5.4 layout, with `references` at 160 and `cipher` at 168; `SSL_set_session` retains the adopted session, releases the previous one, copies its verification result and clears on a null session, and `SSL_SESSION_free` releases the last reference and frees the server-name and ticket bytes. A session with a peer certificate, a shared cipher stack or internals throws, and `SSL_set_session` does not re-select the method from the session version. Closes when: compared with the console.

# libSceLibreSsl3

## add Functional

- [SSL_set_session and SSL_SESSION_free](../../../core/libs/prx/libSceLibreSsl3/src/SslSessionDer.cpp) (libSceLibreSsl3) - `SSL_set_session` still throws for a non-null session: `d2i_SSL_SESSION` builds the LibreSSL 4.0.0 layout with `references` at 184, which the libSceLibreSsl code (`references` at 160) cannot retain. `SSL_SESSION_free` now releases a 4.0 session: earlier references only decrement; the last releases the peer certificate reference, the hostname and ticket buffers, clears the session bytes and frees the session. An unreadable or unwritable session throws `GuestFault`. A null session is cleared or ignored. Nothing is checked on the console. Closes when: the 3.x session has its own retain and release.
