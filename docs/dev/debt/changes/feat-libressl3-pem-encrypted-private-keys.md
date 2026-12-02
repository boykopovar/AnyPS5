# libSceLibreSsl3

## add Functional

- [Encrypted PEM and PKCS#8 keys](../../../core/libs/prx/libSceLibreSsl3/src/PemKeys.cpp) (libSceLibreSsl3) - not measured on a PS5. Encrypted traditional PEM (`AES-128/192/256-CBC`, `DES-EDE3-CBC`, `DES-CBC`), PKCS#8 `ENCRYPTED PRIVATE KEY` (`PBES2`/`PBKDF2` HMAC-MD5/SHA1/SHA224/SHA256/SHA384/SHA512 with those ciphers, `PBES1` MD5/SHA1-DES, `PKCS#12` SHA1-3DES), and `PEM_write_bio_PrivateKey` with `AES-128/192/256-CBC` follow LibreSSL 4.0.0 behaviour and error queues. Other LibreSSL ciphers, PRFs, PBE algorithms, write ciphers outside `AES-128/192/256-CBC`, and BER constructed/indefinite encodings throw through `NotImplemented_nid_no_patch`. Callback lengths above `1024` are rejected (`BadPasswordRead`/`ReadKey`) and `klen == -1` write passwords cap at `65536` bytes for host safety; missing callback/userData uses fixed queues. Closes when: remaining ciphers, PRFs, PBEs, BER forms and console parity land.
