# libSceLibreSsl3

## add Functional

- [EC_GROUP_new_by_curve_name, EC_KEY_new_by_curve_name](../../../core/libs/prx/libSceLibreSsl3/src/EcCurves.cpp) (libSceLibreSsl3) - not checked on a console. They take the 40 curves of LibreSSL 4.0.0 [`ec_curve.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ec/ec_curve.c#L2442-L2457) from libSceLibreSsl; any other positive NID, including the binary, WTLS, IPSec and GOST curves 4.0.0 dropped, gives null and queues `EC_R_UNKNOWN_GROUP`. Closes when: compared with the console.
