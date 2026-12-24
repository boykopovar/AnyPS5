# libSceLibreSsl

## add Functional

- [X509V3_EXT_print](../../../core/libs/prx/libSceLibreSsl/src/X509V3Print.cpp) (libSceLibreSsl) - Console unverified. Values are decoded as DER; LibreSSL's BER tolerance is not reproduced (#25314). A BIT STRING with 32 or more unused bits (an undefined shift in `a_bitstr.c`) still throws `NotImplemented`. Temporaries live in host memory, so an exhausted guest heap does not fail them, and decoded names keep no cached encoding. A parse dump LibreSSL would read past the value, a null extension, a null, negative-length or null-data value, indent `INT_MIN` or an indent overflowing `int`, a dump indent of 67 to 70 (a division by zero in `b_dump.c`) and an SXNET version or ENUMERATED value beyond `long` throw. LibreSSL 2.5.4 openbsd@2e2c612066aa993717528a0249c15c51128d61cb libcrypto: x509v3/v3_prn.c, the `ext_dat.h` printers, asn1/asn1_par.c.
