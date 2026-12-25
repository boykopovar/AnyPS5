# libSceLibreSsl3

## add Functional

- [CRYPTO_num_locks, CRYPTO_THREADID_set_callback, CRYPTO_THREADID_set_numeric](../../../core/libs/prx/libSceLibreSsl3/src/ThreadCallbacks.cpp) (libSceLibreSsl3) - not checked on a console. They follow LibreSSL 4.0.0 [`cryptlib.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/cryptlib.c#L138-L250), which 3.7.3 matches: one lock, every thread id callback is accepted with 1 and never stored, and `CRYPTO_THREADID_set_numeric` leaves the structure as it is. libSceLibreSsl keeps 2.5.4's 41 locks and first callback. Closes when: compared with the console.
