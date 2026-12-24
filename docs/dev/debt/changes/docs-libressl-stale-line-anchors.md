# libSceLibreSsl

## change [SSL_CTX_use_certificate_file]

- [SSL_CTX_use_certificate_file](../../../core/libs/prx/libSceLibreSsl/Export.cpp) is not measured on a PS5. LibreSSL 2.5.4 [`ssl_rsa.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_rsa.c#L421-L460) supports BIO allocation, file-open and invalid-type errors; filename control follows [`bss_file.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L168-L190) and [L235-L265](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L235-L265). ASN.1/PEM decoding and certificate installation throw; this error queue cannot retain upstream `fopen('%s', '%s')` error data.

## change [SSL_get_peer_certificate]

- [SSL_get_peer_certificate](../../../core/libs/prx/libSceLibreSsl/Export.cpp) not measured on a PS5: with a non-null session it throws because the peer certificate layout and reference-count handling are not mapped. It returns null for a null SSL or a connection without a session, following [LibreSSL 2.5.4 `ssl_lib.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c#L799-L814); the return type and argument follow that source and [`ssl.h`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl.h#L1303).

## change [SSL_CTX_use_certificate_chain_file]

- [SSL_CTX_use_certificate_chain_file](../../../core/libs/prx/libSceLibreSsl/Export.cpp) is not measured on a PS5. LibreSSL 2.5.4 [`ssl_rsa.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_rsa.c#L643-L728) clears the error queue after opening the BIO and before PEM parsing; parsing and chain installation throw. BIO filename control is implemented by the shared callback following [`bss_file.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L168-L190) and [L235-L265](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L235-L265); the queue does not retain the upstream fopen error data.
