# libSceLibreSsl3

## change A null output pointer throws instead of an upstream fault

- [tls_config_parse_protocols](../../../core/libs/prx/libSceLibreSsl3/src/TlsProtocols.cpp) is not run on a console, and its TLS configuration interoperability is unverified. A string over 1 MiB throws. Where LibreSSL faults on the final store before freeing its copy of the string, the adapter frees the copy first. Otherwise it follows [LibreSSL 4.0.0 `tls_config.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libtls/tls_config.c#L225-L288): the output is written only for a null string or after the whole list parses, so an invalid list returns -1 even with a null output; an unreadable string, or a null or unwritable output where it is written, faults. Closes when: console grammar and TLS configuration interoperability are measured.
