# libSceLibreSsl3

## add Functional

- [d2i_X509_bio](../../../core/libs/prx/libSceLibreSsl3/src/KeyDer.cpp) (libSceLibreSsl3) - nothing is checked on the console. Reads one definite-length DER object from the BIO through the key decoder's reader, decodes it with the same certificate decoder the PKCS#7 path uses, and replaces the caller's output. Once a whole object is read, the previous `*output` loses one reference and is set to null before decoding, as in LibreSSL 4.0.0 [`asn1_item_d2i_sequence`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/tasn_dec.c#L760-L763), so a malformed certificate returns null and leaves `*output` null; a truncated read returns null and leaves `*output` unchanged. Trailing bytes stay in the BIO for the next read. Closes when: compared with the console.
