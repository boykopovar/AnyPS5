# libSceLibreSsl3

## add Functional

- [BN_hex2bn](../../../core/libs/prx/libSceLibreSsl3/src/BignumHex.cpp) (libSceLibreSsl3) - not checked on a console. It parses with libSceLibreSsl's `BN_hex2bn` and adds the two rules of LibreSSL 4.0.0 [`bn_convert.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/bn/bn_convert.c#L583-L689): a BIGNUM passed in is zeroed before the string is looked at, and a result of zero is never negative. Unreadable or unwritable pointers throw, where LibreSSL dereferences them. Closes when: compared with the console.
