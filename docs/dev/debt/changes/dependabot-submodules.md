# libcurl

## add Functional

- [Backend maintenance](../../../core/libs/prx/libcurl/CMakeLists.txt) - the curl 7.81.0 backend predates [upstream security fixes](https://curl.se/docs/vuln-7.81.0.html). HTTP(S) is enabled with Mbed TLS and nghttp2, so exposure depends on the enabled features. The guest export inventory matches curl 7.73 through 7.85. Native socket hooks, guest allocator callbacks, option enumeration and version info also depend on the backend. Dependabot proposes gitlink version updates. Closes when: a supported backend or security backports pass guest ABI and transfer tests on Linux and Windows.

# libSceLibreSsl

## add Functional

- [Backend maintenance](../../../core/libs/prx/libSceLibreSsl/LibreSslCrypto.cmake) - the OpenBSD 7.0 snapshot is outside [LibreSSL upstream support](https://www.libressl.org/releases.html). The bundled crypto subset handles certificate and ASN.1 data. TLS transport uses Mbed TLS. X.509 name printing relies on 3.4.1 internal layouts that are opaque in current LibreSSL. Closes when: a maintained crypto backend or security backports preserve the guest layouts, object IDs and error codes in Linux and Windows tests.

# libSceLibreSsl3

## add Functional

- [Backend maintenance](../../../core/libs/prx/libSceLibreSsl3/CMakeLists.txt) - the adapter links the legacy crypto backend through libSceLibreSsl and maps errors from its OpenBSD 7.0 snapshot. The backend pin is outside [LibreSSL upstream support](https://www.libressl.org/releases.html). Closes when: a maintained crypto backend or security backports pass the LibreSSL3 certificate, error queue and import-binding tests.
