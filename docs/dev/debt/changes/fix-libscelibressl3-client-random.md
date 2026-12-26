# libSceLibreSsl

## add Unknown function info

- [SSL_connect and SSL_accept hello randoms](../../../core/libs/prx/libSceLibreSsl/src/SslIo.cpp) (libSceLibreSsl) - nothing is checked on the console. The client and server random of the mbedtls handshake go to offsets 40 and 8 of the 144-byte SSL3 state, where [LibreSSL 2.5.4 ssl3.h](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl3.h#L364-L383) keeps `client_random` and `server_random`. mbedtls exposes them only when it derives the keys, so the engine also reads each from the first record of its hello as that record is sent or received, which sets it when 2.5.4 writes or reads that hello. A peer that splits a hello across records so that its first record ends before the random leaves that random at zero until the keys are derived after the ClientKeyExchange. `SSL_clear` zeroes them, as in 2.5.4. Closes when: the engine follows a hello across records.
