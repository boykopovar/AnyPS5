# libSceLibreSsl3

## add Functional

- [X509V3_EXT_conf_nid](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtConfNid.cpp) (libSceLibreSsl3) - no console check; follows LibreSSL 4.0.0: `DER:` hex is the value; `ASN1:` encodes BOOLEAN, INTEGER, ENUMERATED, NULL, OBJECT, OCTET STRING, BIT STRING, IA5String and UTF8String in the four formats, inside up to 20 `SEQWRAP`, `SETWRAP`, `BITWRAP` and `OCTWRAP`; plain values encode keyUsage, nsCertType, seven IA5 strings, subjectKeyIdentifier colon-separated hex and extendedKeyUsage lists. With a `ctx`, `SEQUENCE` and `SET` encode an empty value; a section fails with `OPERATION_NOT_DEFINED` without `ctx->db`, else throws. Other `ASN1:` tags not missing a value before a comma, `IMP` and `EXP` with a `:`, a non-null `conf` with an `@section` value and plain values for other extension NIDs throw; `IMP` and `EXP` without a `:` and plain values for a non-extension NID return null. The critical flag is 0 or 1; queued errors omit file, line and data. Closes when: compared on console.

## remove `TKGJOgbeyuA`
