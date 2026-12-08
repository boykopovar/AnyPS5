# libSceLibreSsl3

## add Functional

- [`d2i_X509_bio`](../../../core/libs/prx/libSceLibreSsl3/src/X509Bio.cpp) has unverified PS5 signature, BIO and X509 layouts and console behavior. Buffering and callbacks adapt OpenBSD [`a_d2i_fp.c`](https://github.com/libressl/openbsd/blob/078b3d1df8ca2011c1605cd40418c58fa0f5b143/src/lib/libcrypto/asn1/a_d2i_fp.c) at `078b3d1` and can read ahead by a header. Unlike that revision, constructed children cannot cross a definite parent, and only primitive universal tag zero ends an indefinite level. Null or unreadable initial BIO state queues BIO unsupported-method and ASN.1 not-enough-data; console errors are unverified. Inaccessible output storage or callback-invalidated BIO state throws instead of faulting. Closes when: compared with the console.

# libSceLibreSsl

## add Unknown function info

- [d2i_X509 and X509_free](../../../core/libs/prx/libSceLibreSsl/src/X509.cpp) (libSceLibreSsl) - unverified on PS5. The `Field=` and `Type=` text LibreSSL attaches to decoding errors is not kept, as the error queue holds codes only. Freeing a certificate with ex_data, auxiliary data, cached extensions or a decoded public key throws; no export creates them yet. A null input pointer, or a null input with a nonzero length, throws where LibreSSL faults. The rest ports the [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/asn1) template decoder and the `X509` items of `x_x509.c`, `x_name.c`, `x_pubkey.c`, `x_algor.c`, `x_val.c` and `x_exten.c` over the 176-byte `X509`; `guest_libressl_oracle` (`ANYPS5_LIBRESSL_ORACLE`) compares fields, consumed length and error codes with LibreSSL 2.5.4 on generated and mutated certificates, on hosts whose `long` is 8 bytes as in the guest

## change [PEM_read_X509]

- [PEM_read_X509](../../../core/libs/prx/libSceLibreSsl/src/PemX509.cpp) is not measured on a PS5; the FILE-to-BIO forwarding follows [LibreSSL 2.5.4 pem_x509.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/pem/pem_x509.c#L69-L73) and [pem_lib.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/pem/pem_lib.c#L171-L184). The file BIO is borrowed and freed without closing the stream. A null FILE rejects BIO construction and queues PEM buffer-library failure; an empty file returns null and queues `PEM_R_NO_START_LINE`. BIO allocation failure queues BIO malloc failure then PEM buffer-library failure. A complete certificate record is read as the `PEM_read_bio_X509` entry describes and then throws in the shared PEM reader before calling the X509 decoder. Closes when: the complete-record decoding path is connected and the console export is measured on PS5

## change [X509_get_issuer_name, X509_get_subject_name, X509_get_serialNumber]

- [X509_get_issuer_name, X509_get_subject_name, X509_get_serialNumber](../../../core/libs/prx/libSceLibreSsl/src/X509.cpp) (libSceLibreSsl) - nothing is checked on the console. Layouts and results follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/x509) `x509.h` and `x509_cmp.c`, the version in the [firmware 13.40 measurements](https://github.com/boykopovar/AnyPS5/discussions/8981#discussioncomment-19111214). A null certificate or certificate info, which LibreSSL dereferences, throws

## change [PEM_read_bio_X509]

- [PEM_read_bio_X509](../../../core/libs/prx/libSceLibreSsl/src/PemReadBioX509.cpp) is not measured on a PS5. It reads the first `CERTIFICATE` or `X509 CERTIFICATE` record and then throws in the shared PEM reader before calling the implemented `d2i_X509` decoder. The reader follows 2.5.4 [`pem_lib.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/pem/pem_lib.c) (`PEM_read_bio`, `check_pem`, `PEM_bytes_read_bio`, `PEM_get_EVP_CIPHER_INFO`) and the base64 decoder of [`encode.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/encode.c#L217-L423). A `Proc-Type: 4,ENCRYPTED` header followed by `DEK-Info` throws: cipher lookup and decryption are not modelled, so the password callback is never called. The `Expecting: %s` data that 2.5.4 attaches to `PEM_R_NO_START_LINE` is not kept, because the error queue holds codes only.
