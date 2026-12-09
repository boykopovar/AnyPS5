# libSceLibreSsl3

## add Functional

- [X509_EXTENSION_get_object, X509_EXTENSION_get_data and X509_EXTENSION_get_critical](../../../core/libs/prx/libSceLibreSsl3/src/X509ExtensionAccessors.cpp) (libSceLibreSsl3) - nothing is checked on the console. They return the borrowed object, the borrowed octet string and `1` for a positive critical flag, as [LibreSSL 4.0.0 x509_v3.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_v3.c#L274-L298) does. A null extension returns null, a non-positive critical flag returns `0`, and an extension pointer that cannot be read is an input the console faults on, so it calls `GuestFault` with the extension pointer. The 24-byte `X509_EXTENSION` layout follows LibreSSL 4.0.0 and is not measured on the console. The `Parent export forwarding` entry still counts these three exports because another pending fragment rewrites that entry. Closes when: compared with the console.
