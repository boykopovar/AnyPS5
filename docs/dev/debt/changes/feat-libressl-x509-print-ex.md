# libSceLibreSsl

## add Functional

- [X509_print_ex](../../../core/libs/prx/libSceLibreSsl/src/X509PrintEx.cpp) - Console unverified. Non-RSA/EC key bits or non-RSA EVP_PKEY, unlisted registered EC curves, RSA-PSS SEQUENCE params and unsafe nulls throw. No X509_CERT_AUX_print: LibreSslX509 has no aux data. Close after console check and key/aux. LibreSSL 2.5.4 openbsd@2e2c612066aa993717528a0249c15c51128d61cb libcrypto: asn1/t_{x509,pkey}.c, x509v3/v3_prn.c, rsa/rsa_ameth.c, ec/{ec_ameth,eck_prn}.c, dsa/dsa_ameth.c. Prints header/ver/serial (-1 neg hex), sig alg, issuer/subject (X509_NAME_print_ex mlch/nmindent), validity, SPKI (DER/attached EVP_PKEY RSA, Public-Key: (<bits> bit), 11 named EC curves, null (any alg)/corrupt keys or unknown key/curve OID: Unable to load Public Key), ext (X509V3_EXT_print/ASN1_STRING_print), sig (DSA DER r/s, null/non-SEQUENCE PSS param: INVALID PSS PARAMETERS, 18-byte colon hex). LibreSsl3 forwards via ParentExports.cpp (4.0.0 indents PSS line 9).
