# libcurl

## add Functional

- [`curl_mime_filedata`](../../../core/libs/prx/libcurl/Export.cpp) - whether the console's curl takes the part's file name from `basename(3)` or from curl 7.81.0's own `Curl_basename`, which also splits at `\`, is unverified. The guest path is resolved like `fopen`, curl opens the host path, and the file name is the guest libc `basename` of the guest path; a path that does not resolve gives a file part that cannot be opened and `CURLE_READ_ERROR`, as a path that fails `stat` does. `CURLFORM_FILE` and `CURLFORM_FILECONTENT` parts take the same path. A base name of 1024 bytes or more does not fit `basename`'s buffer: `curl_mime_filedata` throws `std::length_error`, while such a form part fails with `CURLE_READ_ERROR` so that curl frees the form it was building.
