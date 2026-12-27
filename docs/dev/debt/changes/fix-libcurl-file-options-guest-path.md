# libcurl

## add Functional

- [Options that name files](../../../core/libs/prx/libcurl/Export.cpp) (libcurl) - `CURLOPT_ABSTRACT_UNIX_SOCKET`, `CURLOPT_RANDOM_FILE`, `CURLOPT_EGDSOCKET` and the SSH key options still take host paths. The mbedTLS backend never opens `ISSUERCERT` or the `PROXY_` forms. HTTPS transfers in the tests use guest files for `CAINFO`, `SSLCERT`, `SSLKEY` and `PINNEDPUBLICKEY`; `CAPATH` and `CRLFILE` are only loaded. Only a host process can serve `UNIX_SOCKET_PATH`: the guest `socket` rejects `AF_UNIX`. `file://` URLs name host files, not guest paths (UTF-8 on Windows, where ANSI bytes can name another file), and their uploads are not recorded. On Windows curl opens files without the `\\?\` form, so a long host path can fail. File names are resolved like `fopen` when set; an empty name, `-` for the cookie options and a `sha256//` pin pass unchanged, and a path that does not resolve becomes an empty name.
