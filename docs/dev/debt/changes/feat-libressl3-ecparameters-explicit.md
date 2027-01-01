# libSceLibreSsl3

## change [EC_GROUP_cmp]

- [EC_GROUP_cmp](../../../core/libs/prx/libSceLibreSsl3/src/EcGroup.cpp) - not checked on a console. It follows [LibreSSL 4.0.0 `ec_lib.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ec/ec_lib.c#L578-L649): it returns 1 when both groups carry different curve names, and otherwise compares the field prime, curve coefficients, generator, order and cofactor, so a group decoded from explicit parameters equals the named curve with the same parameters. Only prime-field groups exist here. It returns `-1` when an order or cofactor is zero, as LibreSSL does. The `BN_CTX` is unused, and a null group throws instead of crashing. Closes when: compared with the console.
