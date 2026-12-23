# libSceLibreSsl3

## add Functional

- [X509_new](../../../core/libs/prx/libSceLibreSsl3/src/X509New.cpp) (libSceLibreSsl3) - allocates the required `X509` and `X509_CINF` children as LibreSSL 4.0.0 `ASN1_item_new(&X509_it)` does: outer `sigAlg` and `signature`, serial number, inner signature algorithm, issuer and subject names with empty entry stacks and empty modified `bytes` buffers, validity times typed `V_ASN1_UNDEF` (-1) with `ASN1_STRING_FLAG_MSTRING` (0x40), and `X509_PUBKEY` using the shared `OBJ_nid2obj(NID_undef)` algorithm object. Optional version, UIDs and extensions remain null; the cached certificate encoding starts modified and both path lengths start at -1. A failed allocation returns null after releasing the partial certificate. Console behaviour is not measured.
