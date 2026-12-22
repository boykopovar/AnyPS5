# libSceLibreSsl3

## add Functional

- [X509_add1_ext_i2d](../../../core/libs/prx/libSceLibreSsl3/src/X509Add1ExtI2d.cpp) (libSceLibreSsl3) - the basicConstraints, privateKeyUsagePeriod and extendedKeyUsage encoders follow LibreSSL 4.0.0 `i2d_basic_constraints`, `i2d_pkey_usage_period` and `i2d_extended_key_usage`; not measured on a console. basicConstraints omits the CA boolean when `ca` is -1 and otherwise writes true as 0xff or false as 0x00, followed by an optional integer path length; privateKeyUsagePeriod writes implicit `[0]`/`[1]` GeneralizedTime values; extendedKeyUsage writes a sequence of object identifiers from a `LibreSslStack`. A null or invalid value throws `std::invalid_argument`. Other extension types remain unsupported.
