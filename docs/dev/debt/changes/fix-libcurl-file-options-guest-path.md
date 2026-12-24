# libcurl

## add Functional

- [Options that name files](../../../core/libs/prx/libcurl/Export.cpp) (libcurl) - `CURLOPT_ABSTRACT_UNIX_SOCKET`, `CURLOPT_RANDOM_FILE`, `CURLOPT_EGDSOCKET` and the SSH key options still take host paths. The mbedTLS backend never opens `ISSUERCERT` or the `PROXY_` forms, and HTTPS fails with `CURLE_SSL_CONNECT_ERROR` after loading the files (curl calls `mbedtls_ssl_setup` before the defaults mbedTLS 3.6 needs), so tests cover only loading and never `PINNEDPUBLICKEY`. Only a host process can serve `UNIX_SOCKET_PATH`: the guest `socket` rejects `AF_UNIX`. Files a `file://` upload writes are not recorded as written guest paths. On Windows curl opens files by UTF-8 name without the `\\?\` form, so a long host path can fail. File names are resolved like `fopen` when set; an empty name, `-` for the cookie options and a `sha256//` pin pass unchanged, and a path that does not resolve becomes an empty name.
