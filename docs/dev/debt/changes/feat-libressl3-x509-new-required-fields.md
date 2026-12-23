# libSceLibreSsl3

## add Functional

- [X509_new](../../../core/libs/prx/libSceLibreSsl3/src/X509New.cpp) (libSceLibreSsl3) - allocates the required `X509` and `X509_CINF` children as LibreSSL 4.0.0 `ASN1_item_new(&X509_it)` does: outer `sigAlg` and `signature`, serial number, inner signature algorithm, issuer and subject names with empty entry stacks, validity times and `X509_PUBKEY` with algorithm and public-key string; optional version, UIDs and extensions remain null. A failed allocation returns null after releasing the partial certificate. Console behaviour is not measured.
