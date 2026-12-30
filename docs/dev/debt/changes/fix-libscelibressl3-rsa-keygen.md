# libSceLibreSsl3

## add RSA key generation
- [RSA_generate_key_ex](../../../core/libs/prx/libSceLibreSsl3/src/RsaCrypto.cpp) (libSceLibreSsl3) - nothing is checked on the console. A key from the libSceLibreSsl3 `RSA_new` is filled by the generator of libSceLibreSsl ([src/RsaKeygen.cpp](../../../core/libs/prx/libSceLibreSsl/src/RsaKeygen.cpp)), which follows LibreSSL 2.5.4: the `BN_GENCB` calls differ from 4.0.0, whose prime test reports no rounds. Closes when: compared with the console.
