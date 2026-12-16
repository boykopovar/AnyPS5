# libSceLibreSsl

## add Unknown function info

- [X509_verify_cert](../../../core/libs/prx/libSceLibreSsl/src/X509StoreContext.cpp) - not measured on a PS5. The null-context, missing-certificate, set-chain and uninitialized-context paths follow LibreSSL 2.5.4 [`x509_vfy.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/x509/x509_vfy.c#L220-L252): a null context faults where LibreSSL dereferences it; a null certificate queues X509 `X509_R_NO_CERT_SET_FOR_US_TO_VERIFY` (11, 0xfff, 105), sets `error` to `X509_V_ERR_INVALID_CALL` (65) and returns -1; a non-null chain or an `error` other than 65 queues `ERR_R_SHOULD_NOT_HAVE_BEEN_CALLED` (11, 0xfff, 66), sets `error` to 65 and returns -1. A valid context sets `error` to `X509_V_OK` (0) and throws before allocating the chain; chain building and verification are not implemented. Closes when: chain building and verification are implemented and the console export is measured on PS5.
