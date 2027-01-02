# libSceLibreSsl3

## add Functional

- [SSL_alert_desc_string_long](../../../core/libs/prx/libSceLibreSsl3/src/AlertDescription.cpp) (libSceLibreSsl3) - not checked on a console. It follows LibreSSL 4.0.0 [`ssl_stat.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_stat.c#L678-L774), which 3.7.3 matches: the low byte of the value selects the text, the obsolete alerts 21, 41 and 60 give `unknown`, and 109 gives `missing extension`. libSceLibreSsl keeps its 2.5.4 table. Closes when: compared with the console.
