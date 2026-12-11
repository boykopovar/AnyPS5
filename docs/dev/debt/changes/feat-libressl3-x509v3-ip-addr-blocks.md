# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i sbgp_ipAddrBlock](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Method 290, which the `X509V3_EXT_d2i` entry lists as throwing, decodes into the RFC 3779 `IPAddrBlocks` of LibreSSL 4.0.0 [`x509_addr.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_addr.c#L86-L215): a stack of 16-byte `IPAddressFamily` (family octet string and a 16-byte `IPAddressChoice` of inherit, stored as 1, or a stack of 16-byte `IPAddressOrRange` of a prefix bit string or an `IPAddressRange` of two bit strings). Constructed strings are collected as for the other decoders. Malformed values give `tasn_dec.c` reason queues for the tested vectors. Decoding does not canonicalize. Indefinite sequence lengths throw. No `IPAddressFamily_free` exists yet. Closes when: the BER forms are decoded and the module is measured.
