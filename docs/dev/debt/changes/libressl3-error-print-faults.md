# libSceLibreSsl3

## change A null callback with a reportable queued error throws before consuming it

- [ERR_print_errors_cb](../../../core/libs/prx/libSceLibreSsl3/src/ErrorReport.cpp) has no console verification for its callback ABI or diagnostic metadata. It uses the guest pthread handle for the decimal thread prefix and the shared numeric queue with the stored filename and line, following [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/err/err_prn.c). Optional diagnostic text is unavailable. As in [`err_prn.c` L72-92](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/err/err_prn.c#L72-L92), a null callback does nothing on an empty queue and otherwise faults after taking the first error off the queue.
