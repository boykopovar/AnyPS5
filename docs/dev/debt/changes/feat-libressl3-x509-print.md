# libSceLibreSsl3

## add Functional

- [X509_print](../../../core/libs/prx/libSceLibreSsl3/src/X509Print.cpp) (and X509_print_ex) - follows LibreSSL 4.0.0 `asn1/t_x509.c`; the key and extension blocks come from libSceLibreSsl's `X509_print_ex` printer. Differences: CT SCT lists, the CT poison and RFC 3779 address/AS extensions print their raw value; keys other than RSA, the listed EC curves, Ed25519 and X25519 (RSA-PSS, DSA) throw after the text before them; a key is always read from the certificate's DER, not an attached `EVP_PKEY`. `X509_print` throws on RSA-PSS signature parameters and the DSA signature block; `X509_print_ex` keeps the 2.5.4 version and serial forms. Not checked on a console. Closes when: compared with the console.

## remove `LA1MlgDx80o`
