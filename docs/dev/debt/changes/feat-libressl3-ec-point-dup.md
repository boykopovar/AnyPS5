# libSceLibreSsl3

## add Functional

- [EC_POINT_dup](../../../core/libs/prx/libSceLibreSsl3/src/EcPoint.cpp) - not checked on a console. It follows LibreSSL 4.0.0 [`ec_lib.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ec/ec_lib.c#L735-L753) over libSceLibreSsl's points: the copy is made by encoding the source uncompressed and decoding it into a new point of the group, and queues no error code. A source on another curve than the group throws through libSceLibreSsl's same-curve check, where LibreSSL copies it. A null group returns null without queuing `ERR_R_PASSED_NULL_PARAMETER`.

## remove | `EC_POINT_dup` |
